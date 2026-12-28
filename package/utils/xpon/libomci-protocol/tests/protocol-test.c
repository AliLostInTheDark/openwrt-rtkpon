// SPDX-License-Identifier: GPL-2.0-only
#include <assert.h>
#include <errno.h>
#include <stdio.h>
#include <string.h>

#include "../src/me.h"
#include "../src/wire.h"

static unsigned int checks;
#define CHECK(expr) do { assert(expr); checks++; } while (0)

static void attributes(unsigned int profile, const struct omci_me_desc *desc)
{
	unsigned char object[OMCI_MAX_ATTR_DATA], input[OMCI_MAX_ATTR_DATA];
	unsigned char output[OMCI_MAX_ATTR_DATA + 2];
	unsigned int i, size;
	unsigned short mask;
	size_t used;
	int ret;

	for (i = 0; i < sizeof(input); i++)
		input[i] = i + 1;
	memset(object, 0, sizeof(object));
	mask = 0;
	CHECK(!omci_me_decode_create_data(desc, object, &mask, input, sizeof(input)));
	for (i = 0; i < desc->num_attrs; i++) {
		const struct omci_attr_desc *attr = &desc->attrs[i];
		unsigned short id = 0, class_id = 0;
		unsigned int index = 0;
		const struct omci_me_desc *found;
		const struct omci_attr_desc *field;

		CHECK(attr->offset + attr->len <= sizeof(object));
		CHECK(!omci_me_attr_id_profile(profile, desc->class_id, i, &id));
		CHECK(!omci_me_attr_get_profile(profile, id, &class_id, &index, &found, &field));
		CHECK(class_id == desc->class_id && index == i && found == desc && field == attr);
		memset(object, 0, sizeof(object));
		mask = 0;
		ret = omci_me_decode_set_data(desc, object, &mask, attr->mask, input, sizeof(input));
		if (!(attr->mask & desc->valid_attr_mask)) {
			CHECK(ret == -EINVAL);
		} else if (!(attr->access & OMCI_ATTR_ACCESS_WRITE)) {
			CHECK(ret == -EACCES && !mask);
		} else {
			CHECK(!ret && mask == attr->mask);
			CHECK(!memcmp(object + attr->offset, input, attr->len));
			if (attr->len)
				CHECK(omci_me_decode_set_data(desc, object, &mask, attr->mask,
						      input, attr->len - 1) == -EINVAL);
		}
	}
	memcpy(object, input, sizeof(object));
	for (size = 0; size <= OMCI_MAX_ATTR_DATA; size++) {
		memset(output, 0xa5, sizeof(output));
		mask = 0xffff;
		used = sizeof(output);
		ret = omci_me_encode_data(desc, object, 0xffff, output + 1, size, &mask, &used);
		CHECK(ret == 0 || ret == -ENOSPC);
		CHECK(used <= size && output[0] == 0xa5 && output[size + 1] == 0xa5);
		CHECK(!(mask & ~desc->valid_attr_mask));
	}
	CHECK(omci_me_decode_set_data(desc, NULL, &mask, 0, input, 0) == -EINVAL);
	CHECK(omci_me_decode_create_data(desc, object, NULL, input, 0) == -EINVAL);
	CHECK(omci_me_encode_data(desc, NULL, 0, output, 0, &mask, &used) == -EINVAL);
}

static void catalogue(void)
{
	unsigned int profile, classes = 0;

	for (profile = 0; profile <= OMCI_OLT_PROFILE_GENEXIS; profile++) {
		struct omci_me_class class, direct;
		unsigned int index = 0, next = 0, nattrs = 0;
		unsigned char seen[65536] = { 0 };
		int ret;

		while (!(ret = omci_me_class_next_profile(profile, index, &class, &next))) {
			const struct omci_me_desc *desc = omci_me_lookup_profile(profile, class.class_id);

			CHECK(next == index + 1 && !seen[class.class_id]);
			seen[class.class_id] = 1;
			CHECK(!omci_me_class_get_profile(profile, class.class_id, &direct));
			CHECK(!strcmp(class.name, direct.name));
			CHECK(class.category == direct.category && class.support == direct.support &&
			      class.flags == direct.flags && omci_me_active_profile(profile, class.class_id));
			if (desc) {
				unsigned int action;

				nattrs += desc->num_attrs;
				for (action = 0; action < 32; action++)
					CHECK(omci_me_action_allowed_profile(profile, class.class_id, action) ==
					      !!(desc->actions & OMCI_BIT(action)));
				CHECK(!omci_me_action_allowed_profile(profile, class.class_id, 32));
				attributes(profile, desc);
			}
			index = next;
			classes++;
		}
		CHECK(ret == -ENOENT && index > 0);
		CHECK(nattrs == omci_me_attr_count_profile(profile));
		CHECK(omci_me_attr_get_profile(profile, 0, NULL, NULL, NULL, NULL) == -EINVAL);
		CHECK(omci_me_attr_get_profile(profile, nattrs + 1, NULL, NULL, NULL, NULL) == -ENOENT);
	}
	for (; profile <= 255; profile++) {
		CHECK(!omci_me_lookup_profile(profile, OMCI_CLASS_ONU_G));
		CHECK(!omci_me_active_profile(profile, OMCI_CLASS_ONU_G));
		CHECK(!omci_me_attr_count_profile(profile));
	}
	CHECK(classes > 100);
	CHECK(!strcmp(omci_me_class_name(OMCI_OLT_PROFILE_GENERIC, 418), "EFM bonding group"));
	CHECK(!strcmp(omci_me_class_name(OMCI_OLT_PROFILE_GENERIC, 426), "Threshold data 64-bit"));
}

static void profiles(void)
{
	static const struct { const char *vendor; unsigned int profile; } vendors[] = {
		{ "ALCL", OMCI_OLT_PROFILE_NOKIA_ALCL }, { "noki", OMCI_OLT_PROFILE_NOKIA_ALCL },
		{ "DSNW", OMCI_OLT_PROFILE_DASAN }, { "dasa", OMCI_OLT_PROFILE_DASAN },
		{ "HWTC", OMCI_OLT_PROFILE_HUAWEI }, { "hwti", OMCI_OLT_PROFILE_HUAWEI },
		{ "FHTT", OMCI_OLT_PROFILE_FIBERHOME }, { "fhtc", OMCI_OLT_PROFILE_FIBERHOME },
		{ "ZTEG", OMCI_OLT_PROFILE_ZTE }, { "ztec", OMCI_OLT_PROFILE_ZTE },
		{ "GNXS", OMCI_OLT_PROFILE_GENEXIS }, { "gnxs", OMCI_OLT_PROFILE_GENEXIS },
		{ "TEST", OMCI_OLT_PROFILE_GENERIC }
	};
	struct omci_olt_g olt = { .valid = true, .vendor_id_valid = true };
	unsigned int i;

	CHECK(omci_profile_detect(NULL) == OMCI_OLT_PROFILE_GENERIC);
	for (i = 0; i < sizeof(vendors) / sizeof(vendors[0]); i++) {
		memcpy(olt.vendor_id, vendors[i].vendor, 4);
		CHECK(omci_profile_detect(&olt) == vendors[i].profile);
	}
	olt.vendor_id_valid = false;
	olt.equipment_id_valid = true;
	strcpy(olt.equipment_id, "Huawei OLT");
	CHECK(omci_profile_detect(&olt) == OMCI_OLT_PROFILE_HUAWEI);
	olt.version_valid = true;
	memcpy(olt.version, "a\001b\177c", 6);
	omci_profile_sanitize_olt_g(&olt, OMCI_OLT_QUIRK_SANITIZE_VERSION);
	CHECK(!strcmp(olt.version, "a b c"));
	for (i = 0; i <= 255; i++) {
		unsigned short ani = 0;
		bool known = i >= OMCI_OLT_PROFILE_GENERIC && i <= OMCI_OLT_PROFILE_GENEXIS;
		struct omci_extended_vlan_rule rule = {
			.treat_inner_vid = 4096, .treat_outer_vid = 4096, .treat_inner_pbit = 15
		};

		CHECK(omci_profile_valid(i) == known);
		CHECK(omci_profile_forceable(i) == (i == 0 || (known && i != OMCI_OLT_PROFILE_AUTO)));
		CHECK(omci_profile_resolve_multicast_ani(i, 0x1234, &ani) ==
		      (i == OMCI_OLT_PROFILE_DASAN ? 0 : -EOPNOTSUPP));
		omci_profile_normalize_vlan_rule(i, &rule);
		CHECK(rule.treat_inner_pbit == (i == OMCI_OLT_PROFILE_ZTE ? 8 : 15));
	}
}

static void custom_profiles(void)
{
	const char *path = "/tmp/omci-custom-profiles-test.conf";
	struct omci_olt_g olt = { .valid = true, .vendor_id_valid = true };
	FILE *fp = fopen(path, "w");

	CHECK(fp != NULL);
	if (!fp)
		return;
	fprintf(fp, "# test custom OLT profiles\n");
	fprintf(fp, "syrotech vendor SYRO allow_set_create,vendor_mes\n");
	fprintf(fp, "vsol-olt equip V1600G fake_unsupported,full_uni_id\n");
	fprintf(fp, "bad-line missing-fields\n");
	fprintf(fp, "bad-quirk vendor XXXX no_such_quirk\n");
	fclose(fp);

	CHECK(omci_profiles_load_file(path) == 2);
	CHECK(omci_profiles_custom_count() == 2);
	CHECK(omci_profile_valid(OMCI_OLT_PROFILE_CUSTOM_BASE));
	CHECK(omci_profile_forceable(OMCI_OLT_PROFILE_CUSTOM_BASE));
	CHECK(!strcmp(omci_olt_profile_name(OMCI_OLT_PROFILE_CUSTOM_BASE), "syrotech"));
	CHECK(omci_profile_quirks(OMCI_OLT_PROFILE_CUSTOM_BASE) ==
	      OMCI_OLT_QUIRK_ALLOW_SET_CREATE);

	memcpy(olt.vendor_id, "SYRO", 4);
	CHECK(omci_profile_detect(&olt) == OMCI_OLT_PROFILE_CUSTOM_BASE);

	olt.vendor_id_valid = false;
	olt.equipment_id_valid = true;
	strcpy(olt.equipment_id, "VSOL V1600G-D4");
	CHECK(omci_profile_detect(&olt) == OMCI_OLT_PROFILE_CUSTOM_BASE + 1);
	CHECK(omci_profile_quirks(OMCI_OLT_PROFILE_CUSTOM_BASE + 1) ==
	      OMCI_OLT_QUIRK_FAKE_UNSUPPORTED_SUCCESS);

	omci_profiles_clear_custom();
	CHECK(omci_profiles_custom_count() == 0);
	CHECK(!omci_profile_valid(OMCI_OLT_PROFILE_CUSTOM_BASE));
	remove(path);
}

/* Sizes and access rights of G.988 that other implementations rely on. */
static void layouts(void)
{
	static const struct {
		unsigned int class_id, bit, len, access;
	} attrs[] = {
		/* Actual equipment ID, and protection profile pointer */
		{ 5, 11, 20, OMCI_ATTR_ACCESS_READ },
		{ 5, 10, 1, OMCI_ATTR_ACCESS_READ },
		/* Expected type */
		{ 11, 15, 1, OMCI_ATTR_ACCESS_READ | OMCI_ATTR_ACCESS_WRITE },
		/* Validation scheme, and both parts of the user name */
		{ 148, 15, 1, OMCI_ATTR_ACCESS_READ | OMCI_ATTR_ACCESS_WRITE },
		{ 148, 14, 25, OMCI_ATTR_ACCESS_READ | OMCI_ATTR_ACCESS_WRITE },
		{ 148, 11, 25, OMCI_ATTR_ACCESS_READ | OMCI_ATTR_ACCESS_WRITE },
		/* Encryption key ring */
		{ 268, 6, 1, OMCI_ATTR_ACCESS_READ | OMCI_ATTR_ACCESS_WRITE |
			     OMCI_ATTR_ACCESS_SET_CREATE },
	};
	unsigned int i;

	for (i = 0; i < sizeof(attrs) / sizeof(attrs[0]); i++) {
		const struct omci_me_desc *desc =
			omci_me_lookup_profile(OMCI_OLT_PROFILE_GENERIC, attrs[i].class_id);
		const struct omci_attr_desc *attr;

		CHECK(desc && desc->num_attrs > 15 - attrs[i].bit);
		attr = &desc->attrs[15 - attrs[i].bit];
		CHECK(attr->mask == OMCI_BIT(attrs[i].bit) && attr->len == attrs[i].len &&
		      attr->access == attrs[i].access);
	}
	CHECK(omci_me_lookup_profile(OMCI_OLT_PROFILE_GENERIC, 298)->num_attrs == 5);
}

/* The layout of a vendor ME belongs to the OLT it comes from. */
static void vendor_layouts(void)
{
	static const struct {
		unsigned int profile, class_id, num_attrs, data_len;
		const char *name;
	} classes[] = {
		{ OMCI_OLT_PROFILE_HUAWEI, 350, 16, 37, "Huawei ONU management" },
		{ OMCI_OLT_PROFILE_ZTE, 350, 16, 36, "ZTE ME 350" },
		{ OMCI_OLT_PROFILE_HUAWEI, 377, 16, 376, "Huawei product identification" },
		{ OMCI_OLT_PROFILE_NOKIA_ALCL, 65282, 15, 71, "Nokia ME 65282 PM history data" },
		{ OMCI_OLT_PROFILE_ZTE, 65283, 2, 2, "ZTE ME 65283" },
		{ OMCI_OLT_PROFILE_NOKIA_ALCL, 65283, 8, 32, "Nokia ME 65283" },
		{ OMCI_OLT_PROFILE_ZTE, 65305, 7, 14, "ZTE IP flow filter" },
		{ OMCI_OLT_PROFILE_GENEXIS, 65305, 7, 15, "Genexis IP flow filter" },
		{ OMCI_OLT_PROFILE_HUAWEI, 65321, 8, 17, "Huawei ME 65321" },
		{ OMCI_OLT_PROFILE_ZTE, 65321, 7, 15, "ZTE ME 65321" },
		{ OMCI_OLT_PROFILE_GENERIC, 65321, 6, 11, "CTC WAN service binding" },
	};
	unsigned char object[OMCI_MAX_ATTR_DATA] = { 0 };
	unsigned char data[] = { 1, 2, 3, 0, 0, 0, 4 };
	unsigned short mask = 0;
	unsigned int i;

	for (i = 0; i < sizeof(classes) / sizeof(classes[0]); i++) {
		const struct omci_me_desc *desc =
			omci_me_lookup_profile(classes[i].profile, classes[i].class_id);

		CHECK(desc && desc->num_attrs == classes[i].num_attrs &&
		      desc->data_len == classes[i].data_len);
		CHECK(!strcmp(omci_me_class_name(classes[i].profile, classes[i].class_id),
			      classes[i].name));
	}
	CHECK(!omci_me_lookup_profile(OMCI_OLT_PROFILE_GENERIC, 350));

	/* A Set of attributes 1, 3, 4 and 6 of the Huawei ONU management */
	CHECK(!omci_me_decode_set_data(omci_me_lookup_profile(OMCI_OLT_PROFILE_HUAWEI, 350),
				       object, &mask, 0xb400, data, sizeof(data)));
	CHECK(object[0] == 1 && !object[1] && object[2] == 2 && object[3] == 3 && object[9] == 4);
}

/* data_len and the masks have to agree with the attributes. */
static void descriptions(void)
{
	unsigned int profile, class_id, i;

	for (profile = OMCI_OLT_PROFILE_GENERIC; profile <= OMCI_OLT_PROFILE_GENEXIS; profile++) {
		for (class_id = 0; class_id < 65536; class_id++) {
			const struct omci_me_desc *desc = omci_me_lookup_profile(profile, class_id);
			unsigned int end = 0, mask = 0;

			if (!desc)
				continue;
			for (i = 0; i < desc->num_attrs; i++) {
				CHECK(!(mask & desc->attrs[i].mask) && desc->attrs[i].offset >= end);
				mask |= desc->attrs[i].mask;
				end = desc->attrs[i].offset + desc->attrs[i].len;
			}
			CHECK(desc->data_len == end && desc->valid_attr_mask == mask &&
			      !(desc->mib_upload_mask & ~mask));
		}
	}
}

int main(void)
{
	catalogue();
	layouts();
	vendor_layouts();
	descriptions();
	profiles();
	custom_profiles();
	printf("%u shared catalogue/attribute/profile checks passed\n", checks);
	return 0;
}
