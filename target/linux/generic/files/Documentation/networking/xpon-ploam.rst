.. SPDX-License-Identifier: GPL-2.0-only

=====================
Activation over PLOAM
=====================

``net/xpon/ploam.c`` implements the ONU side of the GPON activation, ITU-T
G.984.3 clause 10. ``include/net/xpon/ploam.h`` has the messages and the
interface to the MAC driver. EPON does not use PLOAM.

What the MAC driver does
========================

The driver sets ``ploam_ops`` in ``struct xpon_mac_ops``. It calls:

* ``xpon_ploam_rx()`` for each downstream message with a correct CRC, from a
  context that can sleep, and in the order of arrival.
* ``xpon_report_dying_gasp()`` when the supply fails. This can be in hard irq
  context.

The core calls ``state_changed()`` on each change of the state, and the other
callbacks to carry out a message. It holds the PLOAM lock during these calls, so
the driver must not call back into ``net/xpon/ploam.c``. In O3 the MAC answers
the serial number requests on its own.

The Ranging_Time message must take effect before the next bandwidth map. The core
calls ``set_eqd()`` and then ``state_changed()`` with nothing slow in between.

Where the ONU does more than G.984.3
====================================

* It leaves O5 when the OLT stops all grants, if the driver has ``granted()``.
  Some OLTs drop an ONU without a Deactivate_ONU-ID message.
* It is silent for 60 seconds after the OLT has deactivated it twice right after
  the ranging.
* It is silent for up to 60 seconds after the start until user space has set a
  serial number, because an OLT can ban an unknown one.
* It accepts the message 0x81, which some OLTs send in place of
  Disable_Serial_Number.
