// SPDX-License-Identifier: GPL-2.0-only
/*
 * Realtek RTL9601D SPI NOR flash controller
 *
 * Commands go through a data register, one byte at a time. The controller
 * also maps the flash into memory, which is much faster for reads.
 */
#include <dm.h>
#include <spi.h>
#include <spi-mem.h>
#include <asm/io.h>
#include <linux/bitfield.h>
#include <linux/bitops.h>
#include <linux/delay.h>
#include <linux/iopoll.h>
#include <linux/mtd/spi-nor.h>

/* Control and status */
#define SFCSR			0x08
#define  SFCSR_CSB0		BIT(31)		/* chip select 0, active low */
#define  SFCSR_CSB1		BIT(30)
#define  SFCSR_LEN		GENMASK(29, 28)	/* bytes per access - 1 */
#define  SFCSR_RDY		BIT(27)
#define  SFCSR_IO_WIDTH		GENMASK(26, 25)	/* 0: single I/O */
#define  SFCSR_CSB0_STS		BIT(11)
#define  SFCSR_CSB1_STS		BIT(10)
#define  SFCSR_IDLE		BIT(4)
/* Data, the first byte in the top bits */
#define SFDR			0x0c
#define  SFDR_BYTE		GENMASK(31, 24)

#define CS_DELAY_NS		200
#define TIMEOUT_US		20000

struct rtl9601d_spi_priv {
	void __iomem *regs;
	void __iomem *map;
	fdt_size_t map_size;
};

static int rtl9601d_spi_wait(struct rtl9601d_spi_priv *priv, u32 bits)
{
	u32 val;

	return readl_poll_timeout(priv->regs + SFCSR, val,
				  (val & bits) == bits, TIMEOUT_US);
}

/* The chip select may still be low after a read of the memory map */
static int rtl9601d_spi_deselect(struct rtl9601d_spi_priv *priv)
{
	u32 val = readl(priv->regs + SFCSR);

	writel(val & ~(SFCSR_CSB0 | SFCSR_CSB1), priv->regs + SFCSR);
	ndelay(CS_DELAY_NS);
	writel(val | SFCSR_CSB0 | SFCSR_CSB1, priv->regs + SFCSR);
	ndelay(CS_DELAY_NS);

	return rtl9601d_spi_wait(priv, SFCSR_CSB0_STS | SFCSR_CSB1_STS |
				 SFCSR_RDY | SFCSR_IDLE);
}

static int rtl9601d_spi_select(struct rtl9601d_spi_priv *priv)
{
	u32 val;
	int ret;

	ret = rtl9601d_spi_wait(priv, SFCSR_RDY | SFCSR_IDLE);
	if (ret)
		return ret;

	ret = rtl9601d_spi_deselect(priv);
	if (ret)
		return ret;

	clrbits_32(priv->regs + SFCSR,
		   SFCSR_CSB0 | SFCSR_LEN | SFCSR_IO_WIDTH);

	return readl_poll_timeout(priv->regs + SFCSR, val,
				  !(val & SFCSR_CSB0_STS), TIMEOUT_US);
}

static int rtl9601d_spi_write_byte(struct rtl9601d_spi_priv *priv, u8 byte)
{
	writel(FIELD_PREP(SFDR_BYTE, byte), priv->regs + SFDR);

	return rtl9601d_spi_wait(priv, SFCSR_RDY | SFCSR_IDLE);
}

static int rtl9601d_spi_read_byte(struct rtl9601d_spi_priv *priv, u8 *byte)
{
	*byte = FIELD_GET(SFDR_BYTE, readl(priv->regs + SFDR));

	return rtl9601d_spi_wait(priv, SFCSR_RDY | SFCSR_IDLE);
}

static int rtl9601d_spi_transfer(struct rtl9601d_spi_priv *priv,
				 const struct spi_mem_op *op)
{
	const u8 *out = op->data.buf.out;
	u8 *in = op->data.buf.in;
	int i, ret;

	ret = rtl9601d_spi_write_byte(priv, op->cmd.opcode);

	for (i = op->addr.nbytes - 1; !ret && i >= 0; i--)
		ret = rtl9601d_spi_write_byte(priv, op->addr.val >> (8 * i));

	for (i = 0; !ret && i < op->dummy.nbytes; i++)
		ret = rtl9601d_spi_write_byte(priv, 0xff);

	for (i = 0; !ret && i < op->data.nbytes; i++) {
		if (op->data.dir == SPI_MEM_DATA_IN)
			ret = rtl9601d_spi_read_byte(priv, &in[i]);
		else
			ret = rtl9601d_spi_write_byte(priv, out[i]);
	}

	return ret;
}

static bool rtl9601d_spi_can_map(struct rtl9601d_spi_priv *priv,
				 const struct spi_mem_op *op)
{
	return (op->cmd.opcode == SPINOR_OP_READ ||
		op->cmd.opcode == SPINOR_OP_READ_FAST) &&
	       op->addr.nbytes == 3 && op->data.dir == SPI_MEM_DATA_IN &&
	       op->addr.val + op->data.nbytes <= priv->map_size;
}

static int rtl9601d_spi_exec_op(struct spi_slave *slave,
				const struct spi_mem_op *op)
{
	struct rtl9601d_spi_priv *priv = dev_get_priv(slave->dev->parent);
	int ret, err;

	if (rtl9601d_spi_can_map(priv, op)) {
		ret = rtl9601d_spi_deselect(priv);
		if (ret)
			return ret;
		memcpy_fromio(op->data.buf.in, priv->map + op->addr.val,
			      op->data.nbytes);
		return 0;
	}

	ret = rtl9601d_spi_select(priv);
	if (!ret)
		ret = rtl9601d_spi_transfer(priv, op);
	err = rtl9601d_spi_deselect(priv);

	return ret ? ret : err;
}

/* SPL already set the clock and the memory map read command */
static int rtl9601d_spi_set_speed(struct udevice *bus, uint hz)
{
	return 0;
}

static int rtl9601d_spi_set_mode(struct udevice *bus, uint mode)
{
	return 0;
}

static int rtl9601d_spi_probe(struct udevice *bus)
{
	struct rtl9601d_spi_priv *priv = dev_get_priv(bus);

	priv->regs = dev_remap_addr_index(bus, 0);
	priv->map = dev_remap_addr_index(bus, 1);
	if (!priv->regs || !priv->map)
		return -EINVAL;
	dev_read_addr_size_index(bus, 1, &priv->map_size);

	return 0;
}

static const struct spi_controller_mem_ops rtl9601d_spi_mem_ops = {
	.exec_op	= rtl9601d_spi_exec_op,
};

static const struct dm_spi_ops rtl9601d_spi_ops = {
	.mem_ops	= &rtl9601d_spi_mem_ops,
	.set_speed	= rtl9601d_spi_set_speed,
	.set_mode	= rtl9601d_spi_set_mode,
};

static const struct udevice_id rtl9601d_spi_ids[] = {
	{ .compatible = "realtek,rtl9601d-spi" },
	{ }
};

U_BOOT_DRIVER(rtl9601d_spi) = {
	.name		= "rtl9601d_spi",
	.id		= UCLASS_SPI,
	.of_match	= rtl9601d_spi_ids,
	.ops		= &rtl9601d_spi_ops,
	.probe		= rtl9601d_spi_probe,
	.priv_auto	= sizeof(struct rtl9601d_spi_priv),
};
