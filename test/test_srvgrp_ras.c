/*
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * Copyright (c) 2026 SiFive, Inc.
 */

#include <librpmi.h>
#include <stdio.h>
#include "test_common.h"
#include "test_log.h"

#define TEST_EVENT_ID			0x0
#define TEST_REQUEST_STATE_ENABLE	0x1

/* Test error source IDs */
#define TEST_RAS_ERR_SRC_ID_0		0x100
#define TEST_RAS_ERR_SRC_ID_1		0x101
#define TEST_RAS_ERR_SRC_ID_2		0x102
#define TEST_RAS_ERR_SRC_INVALID	0x999

/* Test EINJ instruction indices and register IDs */
#define TEST_RAS_EINJ_NUM_INSTS		2
#define TEST_RAS_EINJ_INST_IDX_0	0
#define TEST_RAS_EINJ_INST_IDX_1	1
#define TEST_RAS_EINJ_INST_INVALID	5

#define TEST_RAS_EINJ_REG_ID_0		0x10
#define TEST_RAS_EINJ_REG_INVALID	0x99
#define TEST_RAS_EINJ_REG_INIT_LO	0xdeadbeefU
#define TEST_RAS_EINJ_REG_INIT_HI	0x01234567U
#define TEST_RAS_EINJ_REG_WRITE_LO	0x89abcdefU
#define TEST_RAS_EINJ_REG_WRITE_HI	0xfedcba98U

static const rpmi_uint32_t test_ras_err_src_ids[] = {
	TEST_RAS_ERR_SRC_ID_0,
	TEST_RAS_ERR_SRC_ID_1,
	TEST_RAS_ERR_SRC_ID_2,
};

/* Mock pending IRQ state per error source (reset on scenario init) */
static rpmi_bool_t test_err_irq_pending[3];

/* Mock EINJ register value (reset on scenario init) */
static rpmi_uint64_t test_einj_reg0_val;

/* Mock GHESv2 descriptor (simplified for testing) */
static rpmi_uint8_t test_ghesv2_desc[] = {
	0x00, 0x01, 0x02, 0x03, 0x04, 0x05, 0x06, 0x07,
	0x08, 0x09, 0x0A, 0x0B, 0x0C, 0x0D, 0x0E, 0x0F,
	0x10, 0x11, 0x12, 0x13, 0x14, 0x15, 0x16, 0x17,
	0x18, 0x19, 0x1A, 0x1B, 0x1C, 0x1D, 0x1E, 0x1F,
};

/* Mock EINJ instruction 0 (32 bytes, fits in a single slot) */
static const rpmi_uint8_t test_einj_inst_0[] = {
	0x00, 0x01, 0x02, 0x03, 0x04, 0x05, 0x06, 0x07,
	0x08, 0x09, 0x0A, 0x0B, 0x0C, 0x0D, 0x0E, 0x0F,
	0x10, 0x11, 0x12, 0x13, 0x14, 0x15, 0x16, 0x17,
	0x18, 0x19, 0x1A, 0x1B, 0x1C, 0x1D, 0x1E, 0x1F,
};

/* Mock EINJ instruction 1 (56 bytes, requires 2 chunks for 64-byte slot: 44 + 12) */
static const rpmi_uint8_t test_einj_inst_1[] = {
	0xA0, 0xA1, 0xA2, 0xA3, 0xA4, 0xA5, 0xA6, 0xA7,
	0xA8, 0xA9, 0xAA, 0xAB, 0xAC, 0xAD, 0xAE, 0xAF,
	0xB0, 0xB1, 0xB2, 0xB3, 0xB4, 0xB5, 0xB6, 0xB7,
	0xB8, 0xB9, 0xBA, 0xBB, 0xBC, 0xBD, 0xBE, 0xBF,
	0xC0, 0xC1, 0xC2, 0xC3, 0xC4, 0xC5, 0xC6, 0xC7,
	0xC8, 0xC9, 0xCA, 0xCB, 0xCC, 0xCD, 0xCE, 0xCF,
	0xD0, 0xD1, 0xD2, 0xD3, 0xD4, 0xD5, 0xD6, 0xD7,
};

/* Test data for ENABLE_NOTIFICATION */
static rpmi_uint32_t enable_notif_reqdata[] = {
	TEST_EVENT_ID,
	TEST_REQUEST_STATE_ENABLE
};

static rpmi_uint32_t enable_notif_expdata[] = {
	RPMI_ERR_NOTSUPP,
};

/* Test data for GET_NUM_ERR_SRCS */
static rpmi_uint32_t get_num_err_srcs_expdata[] = {
	RPMI_SUCCESS,
	3, /* number of error sources */
};

/* Test data for GET_ERR_SRCS_ID_LIST */
static rpmi_uint32_t get_err_srcs_list_reqdata_start0[] = {
	0, /* start_index */
};

static rpmi_uint32_t get_err_srcs_list_expdata_start0[] = {
	RPMI_SUCCESS,
	0, /* FLAGS */
	0, /* REMAINING */
	3, /* RETURNED */
	TEST_RAS_ERR_SRC_ID_0,
	TEST_RAS_ERR_SRC_ID_1,
	TEST_RAS_ERR_SRC_ID_2,
};

static rpmi_uint32_t get_err_srcs_list_reqdata_invalid[] = {
	100, /* invalid start_index */
};

static rpmi_uint32_t get_err_srcs_list_expdata_invalid[] = {
	RPMI_ERR_INVALID_PARAM,
};

static rpmi_uint32_t get_err_srcs_list_reqdata_start1[] = {
	1, /* start_index */
};

static rpmi_uint32_t get_err_srcs_list_expdata_start1[] = {
	RPMI_SUCCESS,
	0, /* FLAGS */
	0, /* REMAINING */
	2, /* RETURNED */
	TEST_RAS_ERR_SRC_ID_1,
	TEST_RAS_ERR_SRC_ID_2,
};

/* Test data for GET_ERR_SRC_DESC */
static rpmi_uint32_t get_err_src_desc_reqdata_valid[] = {
	TEST_RAS_ERR_SRC_ID_0,
	0, /* byte_offset */
};

static rpmi_uint32_t get_err_src_desc_reqdata_invalid_id[] = {
	TEST_RAS_ERR_SRC_INVALID,
	0, /* byte_offset */
};

static rpmi_uint32_t get_err_src_desc_expdata_invalid_id[] = {
	RPMI_ERR_INVALID_PARAM,
};

static rpmi_uint32_t get_err_src_desc_reqdata_invalid_offset[] = {
	TEST_RAS_ERR_SRC_ID_0,
	1000, /* invalid byte_offset */
};

static rpmi_uint32_t get_err_src_desc_expdata_invalid_offset[] = {
	RPMI_ERR_INVALID_PARAM,
};

static rpmi_uint32_t get_err_src_desc_reqdata_offset[] = {
	TEST_RAS_ERR_SRC_ID_0,
	8, /* byte_offset */
};

/* test_ghesv2_desc[8..31] packed as LE uint32 words */
static rpmi_uint32_t get_err_src_desc_expdata_offset[] = {
	RPMI_SUCCESS,
	RPMI_RAS_DESC_FORMAT_GHESV2,
	0,  /* REMAINING = 0 */
	24, /* RETURNED = 24 bytes */
	0x0b0a0908, 0x0f0e0d0c,
	0x13121110, 0x17161514,
	0x1b1a1918, 0x1f1e1d1c,
};

/* Expected data for GET_ERR_SRC_DESC with partial descriptor */
static rpmi_uint32_t get_err_src_desc_expdata_valid[] = {
	RPMI_SUCCESS,
	RPMI_RAS_DESC_FORMAT_GHESV2, /* FLAGS[3:0] = format */
	0, /* REMAINING = 0 (all data returned) */
	32, /* RETURNED = 32 bytes */
	/* First 32 bytes of test_ghesv2_desc */
	0x03020100, 0x07060504, 0x0b0a0908, 0x0f0e0d0c,
	0x13121110, 0x17161514, 0x1b1a1918, 0x1f1e1d1c,
};

/* Test data for ACK_ERR_IRQ */
static rpmi_uint32_t ack_err_irq_reqdata_valid[] = {
	TEST_RAS_ERR_SRC_ID_0,
};

static rpmi_uint32_t ack_err_irq_expdata_success[] = {
	RPMI_SUCCESS,
};

static rpmi_uint32_t ack_err_irq_expdata_invalid_state[] = {
	RPMI_ERR_INVALID_STATE,
};

static rpmi_uint32_t ack_err_irq_reqdata_invalid[] = {
	TEST_RAS_ERR_SRC_INVALID,
};

static rpmi_uint32_t ack_err_irq_expdata_invalid[] = {
	RPMI_ERR_INVALID_PARAM,
};

/* Test data for GET_EINJ_INFO */
static rpmi_uint32_t get_einj_info_expdata[] = {
	RPMI_SUCCESS,
	TEST_RAS_EINJ_NUM_INSTS,
	0, /* FLAGS */
};

/* Test data for GET_EINJ_INST */
static rpmi_uint32_t get_einj_inst_reqdata_valid[] = {
	TEST_RAS_EINJ_INST_IDX_0,
	0, /* byte_offset */
};

static rpmi_uint32_t get_einj_inst_expdata_valid[] = {
	RPMI_SUCCESS,
	0,  /* REMAINING */
	32, /* RETURNED */
	0x03020100, 0x07060504, 0x0b0a0908, 0x0f0e0d0c,
	0x13121110, 0x17161514, 0x1b1a1918, 0x1f1e1d1c,
};

static rpmi_uint32_t get_einj_inst_reqdata_offset[] = {
	TEST_RAS_EINJ_INST_IDX_0,
	8, /* byte_offset */
};

static rpmi_uint32_t get_einj_inst_expdata_offset[] = {
	RPMI_SUCCESS,
	0,  /* REMAINING */
	24, /* RETURNED */
	0x0b0a0908, 0x0f0e0d0c,
	0x13121110, 0x17161514,
	0x1b1a1918, 0x1f1e1d1c,
};

/* Multi-chunk GET_EINJ_INST: 56 bytes in 64-byte slot -> 44 bytes then 12 bytes */
static rpmi_uint32_t get_einj_inst_reqdata_chunk1[] = {
	TEST_RAS_EINJ_INST_IDX_1,
	0, /* byte_offset */
};

static rpmi_uint32_t get_einj_inst_expdata_chunk1[] = {
	RPMI_SUCCESS,
	12, /* REMAINING */
	44, /* RETURNED */
	0xa3a2a1a0, 0xa7a6a5a4, 0xabaaa9a8, 0xafaeadac,
	0xb3b2b1b0, 0xb7b6b5b4, 0xbbbab9b8, 0xbfbebdbc,
	0xc3c2c1c0, 0xc7c6c5c4, 0xcbcac9c8,
};

static rpmi_uint32_t get_einj_inst_reqdata_chunk2[] = {
	TEST_RAS_EINJ_INST_IDX_1,
	44, /* byte_offset */
};

static rpmi_uint32_t get_einj_inst_expdata_chunk2[] = {
	RPMI_SUCCESS,
	0,  /* REMAINING */
	12, /* RETURNED */
	0xcfcecdcc, 0xd3d2d1d0, 0xd7d6d5d4,
};

static rpmi_uint32_t get_einj_inst_reqdata_invalid_idx[] = {
	TEST_RAS_EINJ_INST_INVALID,
	0, /* byte_offset */
};

static rpmi_uint32_t get_einj_inst_reqdata_invalid_offset[] = {
	TEST_RAS_EINJ_INST_IDX_0,
	1000, /* invalid byte_offset */
};

static rpmi_uint32_t get_einj_inst_expdata_invalid[] = {
	RPMI_ERR_INVALID_PARAM,
};

/* Test data for EINJ_READ_REG */
static rpmi_uint32_t einj_read_reg_reqdata_valid[] = {
	TEST_RAS_EINJ_REG_ID_0,
};

static rpmi_uint32_t einj_read_reg_expdata_init[] = {
	RPMI_SUCCESS,
	TEST_RAS_EINJ_REG_INIT_LO,
	TEST_RAS_EINJ_REG_INIT_HI,
};

static rpmi_uint32_t einj_read_reg_expdata_written[] = {
	RPMI_SUCCESS,
	TEST_RAS_EINJ_REG_WRITE_LO,
	TEST_RAS_EINJ_REG_WRITE_HI,
};

static rpmi_uint32_t einj_read_reg_reqdata_invalid[] = {
	TEST_RAS_EINJ_REG_INVALID,
};

static rpmi_uint32_t einj_read_reg_expdata_invalid[] = {
	RPMI_ERR_INVALID_PARAM,
};

/* Test data for EINJ_WRITE_REG */
static rpmi_uint32_t einj_write_reg_reqdata_valid[] = {
	TEST_RAS_EINJ_REG_ID_0,
	TEST_RAS_EINJ_REG_WRITE_LO,
	TEST_RAS_EINJ_REG_WRITE_HI,
};

static rpmi_uint32_t einj_write_reg_expdata_success[] = {
	RPMI_SUCCESS,
};

static rpmi_uint32_t einj_write_reg_reqdata_invalid[] = {
	TEST_RAS_EINJ_REG_INVALID,
	TEST_RAS_EINJ_REG_WRITE_LO,
	TEST_RAS_EINJ_REG_WRITE_HI,
};

static rpmi_uint32_t einj_write_reg_expdata_invalid[] = {
	RPMI_ERR_INVALID_PARAM,
};

/* Shared expected response for unsupported optional ops */
static rpmi_uint32_t test_ras_expdata_notsupp[] = {
	RPMI_ERR_NOTSUPP,
};

static void test_ras_reset_state(void)
{
	test_err_irq_pending[0] = true;
	test_err_irq_pending[1] = true;
	test_err_irq_pending[2] = false;
	test_einj_reg0_val = ((rpmi_uint64_t)TEST_RAS_EINJ_REG_INIT_HI << 32) |
			     TEST_RAS_EINJ_REG_INIT_LO;
}

static enum rpmi_error test_ras_get_num_error_sources(void *priv,
						      rpmi_uint32_t *num_err_srcs)
{
	*num_err_srcs = sizeof(test_ras_err_src_ids) / sizeof(rpmi_uint32_t);
	return RPMI_SUCCESS;
}

static enum rpmi_error test_ras_get_err_src_id_list(void *priv,
						    rpmi_uint32_t start_index,
						    rpmi_uint32_t count,
						    rpmi_uint32_t *ids)
{
	rpmi_uint32_t i;

	for (i = 0; i < count; i++)
		ids[i] = test_ras_err_src_ids[start_index + i];

	return RPMI_SUCCESS;
}

static enum rpmi_error test_ras_get_err_src_desc(void *priv,
						 rpmi_uint32_t err_src_id,
						 struct rpmi_ras_err_src_desc *desc)
{
	if (!desc)
		return RPMI_ERR_INVALID_PARAM;

	/* Only support the test error source IDs */
	if (err_src_id != TEST_RAS_ERR_SRC_ID_0 &&
	    err_src_id != TEST_RAS_ERR_SRC_ID_1 &&
	    err_src_id != TEST_RAS_ERR_SRC_ID_2)
		return RPMI_ERR_INVALID_PARAM;

	desc->err_src_id = err_src_id;
	desc->desc_format = RPMI_RAS_DESC_FORMAT_GHESV2;
	desc->desc_size = sizeof(test_ghesv2_desc);
	desc->desc_data = test_ghesv2_desc;

	printf("get_err_src_desc: ID 0x%x fmt=%d size=%d bytes\n",
	       err_src_id, desc->desc_format, desc->desc_size);

	return RPMI_SUCCESS;
}

static enum rpmi_error test_ras_ack_err_irq(void *priv,
					    rpmi_uint32_t err_src_id)
{
	rpmi_uint32_t i;

	for (i = 0; i < ARRAY_SIZE(test_ras_err_src_ids); i++) {
		if (test_ras_err_src_ids[i] == err_src_id) {
			if (!test_err_irq_pending[i])
				return RPMI_ERR_INVALID_STATE;
			test_err_irq_pending[i] = false;
			return RPMI_SUCCESS;
		}
	}

	return RPMI_ERR_INVALID_PARAM;
}

static enum rpmi_error test_ras_get_einj_info(void *priv,
					      rpmi_uint32_t *num_einj_inst)
{
	*num_einj_inst = TEST_RAS_EINJ_NUM_INSTS;
	return RPMI_SUCCESS;
}

static enum rpmi_error test_ras_get_einj_inst(void *priv,
					      rpmi_uint32_t inst_index,
					      struct rpmi_ras_einj_inst *inst)
{
	if (inst_index == TEST_RAS_EINJ_INST_IDX_0) {
		inst->inst_size = sizeof(test_einj_inst_0);
		inst->inst_data = test_einj_inst_0;
		return RPMI_SUCCESS;
	}

	if (inst_index == TEST_RAS_EINJ_INST_IDX_1) {
		inst->inst_size = sizeof(test_einj_inst_1);
		inst->inst_data = test_einj_inst_1;
		return RPMI_SUCCESS;
	}

	return RPMI_ERR_INVALID_PARAM;
}

static enum rpmi_error test_ras_einj_read_reg(void *priv,
					      rpmi_uint32_t reg_id,
					      rpmi_uint64_t *val)
{
	if (reg_id != TEST_RAS_EINJ_REG_ID_0)
		return RPMI_ERR_INVALID_PARAM;

	*val = test_einj_reg0_val;
	return RPMI_SUCCESS;
}

static enum rpmi_error test_ras_einj_write_reg(void *priv,
					       rpmi_uint32_t reg_id,
					       rpmi_uint64_t val)
{
	if (reg_id != TEST_RAS_EINJ_REG_ID_0)
		return RPMI_ERR_INVALID_PARAM;

	test_einj_reg0_val = val;
	return RPMI_SUCCESS;
}

static struct rpmi_ras_platform_ops test_ras_ops = {
	.get_num_error_sources = test_ras_get_num_error_sources,
	.get_err_src_id_list = test_ras_get_err_src_id_list,
	.get_err_src_desc = test_ras_get_err_src_desc,
	.ack_err_irq = test_ras_ack_err_irq,
	.get_einj_info = test_ras_get_einj_info,
	.get_einj_inst = test_ras_get_einj_inst,
	.einj_read_reg = test_ras_einj_read_reg,
	.einj_write_reg = test_ras_einj_write_reg,
};

/* Minimal v1.0 ops without optional v2.0 callbacks */
static struct rpmi_ras_platform_ops test_ras_v1_ops = {
	.get_num_error_sources = test_ras_get_num_error_sources,
	.get_err_src_id_list = test_ras_get_err_src_id_list,
	.get_err_src_desc = test_ras_get_err_src_desc,
};

static int test_ras_scenario_init(struct rpmi_test_scenario *scene)
{
	int ret;
	struct rpmi_service_group *grp;

	test_ras_reset_state();

	ret = test_scenario_default_init(scene);
	if (ret)
		return RPMI_ERR_FAILED;

	grp = rpmi_service_group_ras_create(&test_ras_ops, NULL);
	if (!grp) {
		printf("failed to create RAS agent service group\n");
		return RPMI_ERR_FAILED;
	}

	rpmi_context_add_group(scene->cntx, grp);
	return 0;
}

static struct rpmi_test_scenario scenario_ras_default = {
	.name = "RAS Agent Service Group",
	.shm_size = RPMI_SHM_SZ,
	.slot_size = RPMI_SLOT_SIZE,
	.max_num_groups = RPMI_SRVGRP_ID_MAX_COUNT,
	.privilege_level = RPMI_PRIVILEGE_M_MODE,
	.priv = NULL,

	.init = test_ras_scenario_init,
	.cleanup = test_scenario_default_cleanup,

	.num_tests = 24,
	.tests = {
		{
			.name = "ENABLE NOTIFICATION TEST (notifications not supported)",
			.attrs = {
				.servicegroup_id = RPMI_SRVGRP_RAS_AGENT,
				.service_id = RPMI_RAS_SRV_ENABLE_NOTIFICATION,
				.flags = RPMI_MSG_NORMAL_REQUEST,
				.request_data = enable_notif_reqdata,
				.request_data_len = sizeof(enable_notif_reqdata),
				.expected_data = enable_notif_expdata,
				.expected_data_len = sizeof(enable_notif_expdata),
			},
			.init_request_data = test_init_request_data_from_attrs,
			.init_expected_data = test_init_expected_data_from_attrs,
		},
		{
			.name = "GET NUM ERR SRCS TEST",
			.attrs = {
				.servicegroup_id = RPMI_SRVGRP_RAS_AGENT,
				.service_id = RPMI_RAS_SRV_GET_NUM_ERR_SRCS,
				.flags = RPMI_MSG_NORMAL_REQUEST,
				.expected_data = get_num_err_srcs_expdata,
				.expected_data_len = sizeof(get_num_err_srcs_expdata),
			},
			.init_expected_data = test_init_expected_data_from_attrs,
		},
		{
			.name = "GET ERR SRCS ID LIST TEST (start_index=0)",
			.attrs = {
				.servicegroup_id = RPMI_SRVGRP_RAS_AGENT,
				.service_id = RPMI_RAS_SRV_GET_ERR_SRCS_ID_LIST,
				.flags = RPMI_MSG_NORMAL_REQUEST,
				.request_data = get_err_srcs_list_reqdata_start0,
				.request_data_len = sizeof(get_err_srcs_list_reqdata_start0),
				.expected_data = get_err_srcs_list_expdata_start0,
				.expected_data_len = sizeof(get_err_srcs_list_expdata_start0),
			},
			.init_request_data = test_init_request_data_from_attrs,
			.init_expected_data = test_init_expected_data_from_attrs,
		},
		{
			.name = "GET ERR SRCS ID LIST TEST (start_index=1)",
			.attrs = {
				.servicegroup_id = RPMI_SRVGRP_RAS_AGENT,
				.service_id = RPMI_RAS_SRV_GET_ERR_SRCS_ID_LIST,
				.flags = RPMI_MSG_NORMAL_REQUEST,
				.request_data = get_err_srcs_list_reqdata_start1,
				.request_data_len = sizeof(get_err_srcs_list_reqdata_start1),
				.expected_data = get_err_srcs_list_expdata_start1,
				.expected_data_len = sizeof(get_err_srcs_list_expdata_start1),
			},
			.init_request_data = test_init_request_data_from_attrs,
			.init_expected_data = test_init_expected_data_from_attrs,
		},
		{
			.name = "GET ERR SRCS ID LIST TEST (invalid start_index)",
			.attrs = {
				.servicegroup_id = RPMI_SRVGRP_RAS_AGENT,
				.service_id = RPMI_RAS_SRV_GET_ERR_SRCS_ID_LIST,
				.flags = RPMI_MSG_NORMAL_REQUEST,
				.request_data = get_err_srcs_list_reqdata_invalid,
				.request_data_len = sizeof(get_err_srcs_list_reqdata_invalid),
				.expected_data = get_err_srcs_list_expdata_invalid,
				.expected_data_len = sizeof(get_err_srcs_list_expdata_invalid),
			},
			.init_request_data = test_init_request_data_from_attrs,
			.init_expected_data = test_init_expected_data_from_attrs,
		},
		{
			.name = "GET ERR SRC DESC TEST (valid error source)",
			.attrs = {
				.servicegroup_id = RPMI_SRVGRP_RAS_AGENT,
				.service_id = RPMI_RAS_SRV_GET_ERR_SRC_DESC,
				.flags = RPMI_MSG_NORMAL_REQUEST,
				.request_data = get_err_src_desc_reqdata_valid,
				.request_data_len = sizeof(get_err_src_desc_reqdata_valid),
				.expected_data = get_err_src_desc_expdata_valid,
				.expected_data_len = sizeof(get_err_src_desc_expdata_valid),
			},
			.init_request_data = test_init_request_data_from_attrs,
			.init_expected_data = test_init_expected_data_from_attrs,
		},
		{
			.name = "GET ERR SRC DESC TEST (invalid error source ID)",
			.attrs = {
				.servicegroup_id = RPMI_SRVGRP_RAS_AGENT,
				.service_id = RPMI_RAS_SRV_GET_ERR_SRC_DESC,
				.flags = RPMI_MSG_NORMAL_REQUEST,
				.request_data = get_err_src_desc_reqdata_invalid_id,
				.request_data_len = sizeof(get_err_src_desc_reqdata_invalid_id),
				.expected_data = get_err_src_desc_expdata_invalid_id,
				.expected_data_len = sizeof(get_err_src_desc_expdata_invalid_id),
			},
			.init_request_data = test_init_request_data_from_attrs,
			.init_expected_data = test_init_expected_data_from_attrs,
		},
		{
			.name = "GET ERR SRC DESC TEST (non-zero byte offset)",
			.attrs = {
				.servicegroup_id = RPMI_SRVGRP_RAS_AGENT,
				.service_id = RPMI_RAS_SRV_GET_ERR_SRC_DESC,
				.flags = RPMI_MSG_NORMAL_REQUEST,
				.request_data = get_err_src_desc_reqdata_offset,
				.request_data_len = sizeof(get_err_src_desc_reqdata_offset),
				.expected_data = get_err_src_desc_expdata_offset,
				.expected_data_len = sizeof(get_err_src_desc_expdata_offset),
			},
			.init_request_data = test_init_request_data_from_attrs,
			.init_expected_data = test_init_expected_data_from_attrs,
		},
		{
			.name = "GET ERR SRC DESC TEST (invalid byte offset)",
			.attrs = {
				.servicegroup_id = RPMI_SRVGRP_RAS_AGENT,
				.service_id = RPMI_RAS_SRV_GET_ERR_SRC_DESC,
				.flags = RPMI_MSG_NORMAL_REQUEST,
				.request_data = get_err_src_desc_reqdata_invalid_offset,
				.request_data_len = sizeof(get_err_src_desc_reqdata_invalid_offset),
				.expected_data = get_err_src_desc_expdata_invalid_offset,
				.expected_data_len =
					sizeof(get_err_src_desc_expdata_invalid_offset),
			},
			.init_request_data = test_init_request_data_from_attrs,
			.init_expected_data = test_init_expected_data_from_attrs,
		},
		{
			.name = "ACK ERR IRQ TEST (valid pending error source)",
			.attrs = {
				.servicegroup_id = RPMI_SRVGRP_RAS_AGENT,
				.service_id = RPMI_RAS_SRV_ACK_ERR_IRQ,
				.flags = RPMI_MSG_NORMAL_REQUEST,
				.request_data = ack_err_irq_reqdata_valid,
				.request_data_len = sizeof(ack_err_irq_reqdata_valid),
				.expected_data = ack_err_irq_expdata_success,
				.expected_data_len = sizeof(ack_err_irq_expdata_success),
			},
			.init_request_data = test_init_request_data_from_attrs,
			.init_expected_data = test_init_expected_data_from_attrs,
		},
		{
			.name = "ACK ERR IRQ TEST (no error pending)",
			.attrs = {
				.servicegroup_id = RPMI_SRVGRP_RAS_AGENT,
				.service_id = RPMI_RAS_SRV_ACK_ERR_IRQ,
				.flags = RPMI_MSG_NORMAL_REQUEST,
				.request_data = ack_err_irq_reqdata_valid,
				.request_data_len = sizeof(ack_err_irq_reqdata_valid),
				.expected_data = ack_err_irq_expdata_invalid_state,
				.expected_data_len = sizeof(ack_err_irq_expdata_invalid_state),
			},
			.init_request_data = test_init_request_data_from_attrs,
			.init_expected_data = test_init_expected_data_from_attrs,
		},
		{
			.name = "ACK ERR IRQ TEST (invalid error source ID)",
			.attrs = {
				.servicegroup_id = RPMI_SRVGRP_RAS_AGENT,
				.service_id = RPMI_RAS_SRV_ACK_ERR_IRQ,
				.flags = RPMI_MSG_NORMAL_REQUEST,
				.request_data = ack_err_irq_reqdata_invalid,
				.request_data_len = sizeof(ack_err_irq_reqdata_invalid),
				.expected_data = ack_err_irq_expdata_invalid,
				.expected_data_len = sizeof(ack_err_irq_expdata_invalid),
			},
			.init_request_data = test_init_request_data_from_attrs,
			.init_expected_data = test_init_expected_data_from_attrs,
		},
		{
			.name = "GET EINJ INFO TEST",
			.attrs = {
				.servicegroup_id = RPMI_SRVGRP_RAS_AGENT,
				.service_id = RPMI_RAS_SRV_GET_EINJ_INFO,
				.flags = RPMI_MSG_NORMAL_REQUEST,
				.expected_data = get_einj_info_expdata,
				.expected_data_len = sizeof(get_einj_info_expdata),
			},
			.init_expected_data = test_init_expected_data_from_attrs,
		},
		{
			.name = "GET EINJ INST TEST (valid index, offset 0)",
			.attrs = {
				.servicegroup_id = RPMI_SRVGRP_RAS_AGENT,
				.service_id = RPMI_RAS_SRV_GET_EINJ_INST,
				.flags = RPMI_MSG_NORMAL_REQUEST,
				.request_data = get_einj_inst_reqdata_valid,
				.request_data_len = sizeof(get_einj_inst_reqdata_valid),
				.expected_data = get_einj_inst_expdata_valid,
				.expected_data_len = sizeof(get_einj_inst_expdata_valid),
			},
			.init_request_data = test_init_request_data_from_attrs,
			.init_expected_data = test_init_expected_data_from_attrs,
		},
		{
			.name = "GET EINJ INST TEST (non-zero byte offset)",
			.attrs = {
				.servicegroup_id = RPMI_SRVGRP_RAS_AGENT,
				.service_id = RPMI_RAS_SRV_GET_EINJ_INST,
				.flags = RPMI_MSG_NORMAL_REQUEST,
				.request_data = get_einj_inst_reqdata_offset,
				.request_data_len = sizeof(get_einj_inst_reqdata_offset),
				.expected_data = get_einj_inst_expdata_offset,
				.expected_data_len = sizeof(get_einj_inst_expdata_offset),
			},
			.init_request_data = test_init_request_data_from_attrs,
			.init_expected_data = test_init_expected_data_from_attrs,
		},
		{
			.name = "GET EINJ INST TEST (multi-chunk part 1)",
			.attrs = {
				.servicegroup_id = RPMI_SRVGRP_RAS_AGENT,
				.service_id = RPMI_RAS_SRV_GET_EINJ_INST,
				.flags = RPMI_MSG_NORMAL_REQUEST,
				.request_data = get_einj_inst_reqdata_chunk1,
				.request_data_len = sizeof(get_einj_inst_reqdata_chunk1),
				.expected_data = get_einj_inst_expdata_chunk1,
				.expected_data_len = sizeof(get_einj_inst_expdata_chunk1),
			},
			.init_request_data = test_init_request_data_from_attrs,
			.init_expected_data = test_init_expected_data_from_attrs,
		},
		{
			.name = "GET EINJ INST TEST (multi-chunk part 2)",
			.attrs = {
				.servicegroup_id = RPMI_SRVGRP_RAS_AGENT,
				.service_id = RPMI_RAS_SRV_GET_EINJ_INST,
				.flags = RPMI_MSG_NORMAL_REQUEST,
				.request_data = get_einj_inst_reqdata_chunk2,
				.request_data_len = sizeof(get_einj_inst_reqdata_chunk2),
				.expected_data = get_einj_inst_expdata_chunk2,
				.expected_data_len = sizeof(get_einj_inst_expdata_chunk2),
			},
			.init_request_data = test_init_request_data_from_attrs,
			.init_expected_data = test_init_expected_data_from_attrs,
		},
		{
			.name = "GET EINJ INST TEST (invalid index)",
			.attrs = {
				.servicegroup_id = RPMI_SRVGRP_RAS_AGENT,
				.service_id = RPMI_RAS_SRV_GET_EINJ_INST,
				.flags = RPMI_MSG_NORMAL_REQUEST,
				.request_data = get_einj_inst_reqdata_invalid_idx,
				.request_data_len = sizeof(get_einj_inst_reqdata_invalid_idx),
				.expected_data = get_einj_inst_expdata_invalid,
				.expected_data_len = sizeof(get_einj_inst_expdata_invalid),
			},
			.init_request_data = test_init_request_data_from_attrs,
			.init_expected_data = test_init_expected_data_from_attrs,
		},
		{
			.name = "GET EINJ INST TEST (invalid byte offset)",
			.attrs = {
				.servicegroup_id = RPMI_SRVGRP_RAS_AGENT,
				.service_id = RPMI_RAS_SRV_GET_EINJ_INST,
				.flags = RPMI_MSG_NORMAL_REQUEST,
				.request_data = get_einj_inst_reqdata_invalid_offset,
				.request_data_len = sizeof(get_einj_inst_reqdata_invalid_offset),
				.expected_data = get_einj_inst_expdata_invalid,
				.expected_data_len = sizeof(get_einj_inst_expdata_invalid),
			},
			.init_request_data = test_init_request_data_from_attrs,
			.init_expected_data = test_init_expected_data_from_attrs,
		},
		{
			.name = "EINJ READ REG TEST (valid register ID)",
			.attrs = {
				.servicegroup_id = RPMI_SRVGRP_RAS_AGENT,
				.service_id = RPMI_RAS_SRV_EINJ_READ_REG,
				.flags = RPMI_MSG_NORMAL_REQUEST,
				.request_data = einj_read_reg_reqdata_valid,
				.request_data_len = sizeof(einj_read_reg_reqdata_valid),
				.expected_data = einj_read_reg_expdata_init,
				.expected_data_len = sizeof(einj_read_reg_expdata_init),
			},
			.init_request_data = test_init_request_data_from_attrs,
			.init_expected_data = test_init_expected_data_from_attrs,
		},
		{
			.name = "EINJ READ REG TEST (invalid register ID)",
			.attrs = {
				.servicegroup_id = RPMI_SRVGRP_RAS_AGENT,
				.service_id = RPMI_RAS_SRV_EINJ_READ_REG,
				.flags = RPMI_MSG_NORMAL_REQUEST,
				.request_data = einj_read_reg_reqdata_invalid,
				.request_data_len = sizeof(einj_read_reg_reqdata_invalid),
				.expected_data = einj_read_reg_expdata_invalid,
				.expected_data_len = sizeof(einj_read_reg_expdata_invalid),
			},
			.init_request_data = test_init_request_data_from_attrs,
			.init_expected_data = test_init_expected_data_from_attrs,
		},
		{
			.name = "EINJ WRITE REG TEST (valid register ID)",
			.attrs = {
				.servicegroup_id = RPMI_SRVGRP_RAS_AGENT,
				.service_id = RPMI_RAS_SRV_EINJ_WRITE_REG,
				.flags = RPMI_MSG_NORMAL_REQUEST,
				.request_data = einj_write_reg_reqdata_valid,
				.request_data_len = sizeof(einj_write_reg_reqdata_valid),
				.expected_data = einj_write_reg_expdata_success,
				.expected_data_len = sizeof(einj_write_reg_expdata_success),
			},
			.init_request_data = test_init_request_data_from_attrs,
			.init_expected_data = test_init_expected_data_from_attrs,
		},
		{
			.name = "EINJ READ REG TEST (verify written value)",
			.attrs = {
				.servicegroup_id = RPMI_SRVGRP_RAS_AGENT,
				.service_id = RPMI_RAS_SRV_EINJ_READ_REG,
				.flags = RPMI_MSG_NORMAL_REQUEST,
				.request_data = einj_read_reg_reqdata_valid,
				.request_data_len = sizeof(einj_read_reg_reqdata_valid),
				.expected_data = einj_read_reg_expdata_written,
				.expected_data_len = sizeof(einj_read_reg_expdata_written),
			},
			.init_request_data = test_init_request_data_from_attrs,
			.init_expected_data = test_init_expected_data_from_attrs,
		},
		{
			.name = "EINJ WRITE REG TEST (invalid register ID)",
			.attrs = {
				.servicegroup_id = RPMI_SRVGRP_RAS_AGENT,
				.service_id = RPMI_RAS_SRV_EINJ_WRITE_REG,
				.flags = RPMI_MSG_NORMAL_REQUEST,
				.request_data = einj_write_reg_reqdata_invalid,
				.request_data_len = sizeof(einj_write_reg_reqdata_invalid),
				.expected_data = einj_write_reg_expdata_invalid,
				.expected_data_len = sizeof(einj_write_reg_expdata_invalid),
			},
			.init_request_data = test_init_request_data_from_attrs,
			.init_expected_data = test_init_expected_data_from_attrs,
		},
	},
};

/* S-mode scenario: create context with RPMI_PRIVILEGE_S_MODE */
static int test_ras_smode_scenario_init(struct rpmi_test_scenario *scene)
{
	struct rpmi_service_group *grp;

	test_ras_reset_state();

	scene->shm = rpmi_env_zalloc(scene->shm_size);
	if (!scene->shm)
		return RPMI_ERR_FAILED;

	scene->shmem = rpmi_shmem_create("test_shmem",
					 (unsigned long)scene->shm, scene->shm_size,
					 &rpmi_shmem_simple_ops, NULL);
	if (!scene->shmem) {
		rpmi_env_free(scene->shm);
		scene->shm = NULL;
		return RPMI_ERR_FAILED;
	}

	scene->xport = rpmi_transport_shmem_create("test_transport", scene->slot_size,
						   ((scene->shm_size * 3) / 4) / 2,
						   ((scene->shm_size * 1) / 4) / 2,
						   scene->shmem);
	if (!scene->xport) {
		rpmi_shmem_destroy(scene->shmem);
		scene->shmem = NULL;
		rpmi_env_free(scene->shm);
		scene->shm = NULL;
		return RPMI_ERR_FAILED;
	}

	scene->cntx = rpmi_context_create("test_context_smode", scene->xport,
					  scene->max_num_groups,
					  RPMI_PRIVILEGE_S_MODE,
					  scene->base.plat_info_len, scene->base.plat_info);
	if (!scene->cntx) {
		rpmi_transport_shmem_destroy(scene->xport);
		scene->xport = NULL;
		rpmi_shmem_destroy(scene->shmem);
		scene->shmem = NULL;
		rpmi_env_free(scene->shm);
		scene->shm = NULL;
		return RPMI_ERR_FAILED;
	}

	scene->token_sequence = 0;

	grp = rpmi_service_group_ras_create(&test_ras_ops, NULL);
	if (!grp) {
		printf("failed to create RAS agent service group\n");
		return RPMI_ERR_FAILED;
	}

	rpmi_context_add_group(scene->cntx, grp);
	return 0;
}

static struct rpmi_test_scenario scenario_ras_smode = {
	.name = "RAS Agent Service Group (S-mode)",
	.shm_size = RPMI_SHM_SZ,
	.slot_size = RPMI_SLOT_SIZE,
	.max_num_groups = RPMI_SRVGRP_ID_MAX_COUNT,
	.priv = NULL,

	.init = test_ras_smode_scenario_init,
	.cleanup = test_scenario_default_cleanup,

	.num_tests = 9,
	.tests = {
		{
			.name = "S-MODE: ENABLE NOTIFICATION TEST",
			.attrs = {
				.servicegroup_id = RPMI_SRVGRP_RAS_AGENT,
				.service_id = RPMI_RAS_SRV_ENABLE_NOTIFICATION,
				.flags = RPMI_MSG_NORMAL_REQUEST,
				.request_data = enable_notif_reqdata,
				.request_data_len = sizeof(enable_notif_reqdata),
				.expected_data = enable_notif_expdata,
				.expected_data_len = sizeof(enable_notif_expdata),
			},
			.init_request_data = test_init_request_data_from_attrs,
			.init_expected_data = test_init_expected_data_from_attrs,
		},
		{
			.name = "S-MODE: GET NUM ERR SRCS TEST",
			.attrs = {
				.servicegroup_id = RPMI_SRVGRP_RAS_AGENT,
				.service_id = RPMI_RAS_SRV_GET_NUM_ERR_SRCS,
				.flags = RPMI_MSG_NORMAL_REQUEST,
				.expected_data = get_num_err_srcs_expdata,
				.expected_data_len = sizeof(get_num_err_srcs_expdata),
			},
			.init_expected_data = test_init_expected_data_from_attrs,
		},
		{
			.name = "S-MODE: GET ERR SRCS ID LIST TEST (start_index=0)",
			.attrs = {
				.servicegroup_id = RPMI_SRVGRP_RAS_AGENT,
				.service_id = RPMI_RAS_SRV_GET_ERR_SRCS_ID_LIST,
				.flags = RPMI_MSG_NORMAL_REQUEST,
				.request_data = get_err_srcs_list_reqdata_start0,
				.request_data_len = sizeof(get_err_srcs_list_reqdata_start0),
				.expected_data = get_err_srcs_list_expdata_start0,
				.expected_data_len = sizeof(get_err_srcs_list_expdata_start0),
			},
			.init_request_data = test_init_request_data_from_attrs,
			.init_expected_data = test_init_expected_data_from_attrs,
		},
		{
			.name = "S-MODE: GET ERR SRC DESC TEST (valid error source)",
			.attrs = {
				.servicegroup_id = RPMI_SRVGRP_RAS_AGENT,
				.service_id = RPMI_RAS_SRV_GET_ERR_SRC_DESC,
				.flags = RPMI_MSG_NORMAL_REQUEST,
				.request_data = get_err_src_desc_reqdata_valid,
				.request_data_len = sizeof(get_err_src_desc_reqdata_valid),
				.expected_data = get_err_src_desc_expdata_valid,
				.expected_data_len = sizeof(get_err_src_desc_expdata_valid),
			},
			.init_request_data = test_init_request_data_from_attrs,
			.init_expected_data = test_init_expected_data_from_attrs,
		},
		{
			.name = "S-MODE: ACK ERR IRQ TEST",
			.attrs = {
				.servicegroup_id = RPMI_SRVGRP_RAS_AGENT,
				.service_id = RPMI_RAS_SRV_ACK_ERR_IRQ,
				.flags = RPMI_MSG_NORMAL_REQUEST,
				.request_data = ack_err_irq_reqdata_valid,
				.request_data_len = sizeof(ack_err_irq_reqdata_valid),
				.expected_data = ack_err_irq_expdata_success,
				.expected_data_len = sizeof(ack_err_irq_expdata_success),
			},
			.init_request_data = test_init_request_data_from_attrs,
			.init_expected_data = test_init_expected_data_from_attrs,
		},
		{
			.name = "S-MODE: GET EINJ INFO TEST",
			.attrs = {
				.servicegroup_id = RPMI_SRVGRP_RAS_AGENT,
				.service_id = RPMI_RAS_SRV_GET_EINJ_INFO,
				.flags = RPMI_MSG_NORMAL_REQUEST,
				.expected_data = get_einj_info_expdata,
				.expected_data_len = sizeof(get_einj_info_expdata),
			},
			.init_expected_data = test_init_expected_data_from_attrs,
		},
		{
			.name = "S-MODE: GET EINJ INST TEST",
			.attrs = {
				.servicegroup_id = RPMI_SRVGRP_RAS_AGENT,
				.service_id = RPMI_RAS_SRV_GET_EINJ_INST,
				.flags = RPMI_MSG_NORMAL_REQUEST,
				.request_data = get_einj_inst_reqdata_valid,
				.request_data_len = sizeof(get_einj_inst_reqdata_valid),
				.expected_data = get_einj_inst_expdata_valid,
				.expected_data_len = sizeof(get_einj_inst_expdata_valid),
			},
			.init_request_data = test_init_request_data_from_attrs,
			.init_expected_data = test_init_expected_data_from_attrs,
		},
		{
			.name = "S-MODE: EINJ WRITE REG TEST",
			.attrs = {
				.servicegroup_id = RPMI_SRVGRP_RAS_AGENT,
				.service_id = RPMI_RAS_SRV_EINJ_WRITE_REG,
				.flags = RPMI_MSG_NORMAL_REQUEST,
				.request_data = einj_write_reg_reqdata_valid,
				.request_data_len = sizeof(einj_write_reg_reqdata_valid),
				.expected_data = einj_write_reg_expdata_success,
				.expected_data_len = sizeof(einj_write_reg_expdata_success),
			},
			.init_request_data = test_init_request_data_from_attrs,
			.init_expected_data = test_init_expected_data_from_attrs,
		},
		{
			.name = "S-MODE: EINJ READ REG TEST",
			.attrs = {
				.servicegroup_id = RPMI_SRVGRP_RAS_AGENT,
				.service_id = RPMI_RAS_SRV_EINJ_READ_REG,
				.flags = RPMI_MSG_NORMAL_REQUEST,
				.request_data = einj_read_reg_reqdata_valid,
				.request_data_len = sizeof(einj_read_reg_reqdata_valid),
				.expected_data = einj_read_reg_expdata_written,
				.expected_data_len = sizeof(einj_read_reg_expdata_written),
			},
			.init_request_data = test_init_request_data_from_attrs,
			.init_expected_data = test_init_expected_data_from_attrs,
		},
	},
};

/* Optional ops scenario: v2.0 ops are NULL and must return RPMI_ERR_NOTSUPP */
static int test_ras_notsupp_scenario_init(struct rpmi_test_scenario *scene)
{
	int ret;
	struct rpmi_service_group *grp;

	ret = test_scenario_default_init(scene);
	if (ret)
		return RPMI_ERR_FAILED;

	grp = rpmi_service_group_ras_create(&test_ras_v1_ops, NULL);
	if (!grp) {
		printf("failed to create v1 RAS agent service group\n");
		return RPMI_ERR_FAILED;
	}

	rpmi_context_add_group(scene->cntx, grp);
	return 0;
}

static struct rpmi_test_scenario scenario_ras_notsupp = {
	.name = "RAS Agent Service Group (optional ops unsupported)",
	.shm_size = RPMI_SHM_SZ,
	.slot_size = RPMI_SLOT_SIZE,
	.max_num_groups = RPMI_SRVGRP_ID_MAX_COUNT,
	.privilege_level = RPMI_PRIVILEGE_M_MODE,
	.priv = NULL,

	.init = test_ras_notsupp_scenario_init,
	.cleanup = test_scenario_default_cleanup,

	.num_tests = 5,
	.tests = {
		{
			.name = "NOTSUPP: ACK ERR IRQ TEST",
			.attrs = {
				.servicegroup_id = RPMI_SRVGRP_RAS_AGENT,
				.service_id = RPMI_RAS_SRV_ACK_ERR_IRQ,
				.flags = RPMI_MSG_NORMAL_REQUEST,
				.request_data = ack_err_irq_reqdata_valid,
				.request_data_len = sizeof(ack_err_irq_reqdata_valid),
				.expected_data = test_ras_expdata_notsupp,
				.expected_data_len = sizeof(test_ras_expdata_notsupp),
			},
			.init_request_data = test_init_request_data_from_attrs,
			.init_expected_data = test_init_expected_data_from_attrs,
		},
		{
			.name = "NOTSUPP: GET EINJ INFO TEST",
			.attrs = {
				.servicegroup_id = RPMI_SRVGRP_RAS_AGENT,
				.service_id = RPMI_RAS_SRV_GET_EINJ_INFO,
				.flags = RPMI_MSG_NORMAL_REQUEST,
				.expected_data = test_ras_expdata_notsupp,
				.expected_data_len = sizeof(test_ras_expdata_notsupp),
			},
			.init_expected_data = test_init_expected_data_from_attrs,
		},
		{
			.name = "NOTSUPP: GET EINJ INST TEST",
			.attrs = {
				.servicegroup_id = RPMI_SRVGRP_RAS_AGENT,
				.service_id = RPMI_RAS_SRV_GET_EINJ_INST,
				.flags = RPMI_MSG_NORMAL_REQUEST,
				.request_data = get_einj_inst_reqdata_valid,
				.request_data_len = sizeof(get_einj_inst_reqdata_valid),
				.expected_data = test_ras_expdata_notsupp,
				.expected_data_len = sizeof(test_ras_expdata_notsupp),
			},
			.init_request_data = test_init_request_data_from_attrs,
			.init_expected_data = test_init_expected_data_from_attrs,
		},
		{
			.name = "NOTSUPP: EINJ READ REG TEST",
			.attrs = {
				.servicegroup_id = RPMI_SRVGRP_RAS_AGENT,
				.service_id = RPMI_RAS_SRV_EINJ_READ_REG,
				.flags = RPMI_MSG_NORMAL_REQUEST,
				.request_data = einj_read_reg_reqdata_valid,
				.request_data_len = sizeof(einj_read_reg_reqdata_valid),
				.expected_data = test_ras_expdata_notsupp,
				.expected_data_len = sizeof(test_ras_expdata_notsupp),
			},
			.init_request_data = test_init_request_data_from_attrs,
			.init_expected_data = test_init_expected_data_from_attrs,
		},
		{
			.name = "NOTSUPP: EINJ WRITE REG TEST",
			.attrs = {
				.servicegroup_id = RPMI_SRVGRP_RAS_AGENT,
				.service_id = RPMI_RAS_SRV_EINJ_WRITE_REG,
				.flags = RPMI_MSG_NORMAL_REQUEST,
				.request_data = einj_write_reg_reqdata_valid,
				.request_data_len = sizeof(einj_write_reg_reqdata_valid),
				.expected_data = test_ras_expdata_notsupp,
				.expected_data_len = sizeof(test_ras_expdata_notsupp),
			},
			.init_request_data = test_init_request_data_from_attrs,
			.init_expected_data = test_init_expected_data_from_attrs,
		},
	},
};

/* Big-endian scenario: set is_be on transport, verify IDs are xe32-encoded */
static int test_ras_be_scenario_init(struct rpmi_test_scenario *scene)
{
	int ret;

	ret = test_ras_scenario_init(scene);
	if (ret)
		return ret;

	scene->xport->is_be = true;
	return 0;
}

static rpmi_uint16_t test_be_id_list_init_expected_data(
	struct rpmi_test_scenario *scene,
	struct rpmi_test *test,
	void *data, rpmi_uint16_t max_data_len)
{
	rpmi_uint32_t *d = (rpmi_uint32_t *)data;

	d[0] = rpmi_to_xe32(true, RPMI_SUCCESS);
	d[1] = rpmi_to_xe32(true, 0);                    /* FLAGS */
	d[2] = rpmi_to_xe32(true, 0);                    /* REMAINING */
	d[3] = rpmi_to_xe32(true, 3);                    /* RETURNED */
	d[4] = rpmi_to_xe32(true, TEST_RAS_ERR_SRC_ID_0);
	d[5] = rpmi_to_xe32(true, TEST_RAS_ERR_SRC_ID_1);
	d[6] = rpmi_to_xe32(true, TEST_RAS_ERR_SRC_ID_2);

	return 7 * sizeof(rpmi_uint32_t);
}

static rpmi_uint16_t test_be_einj_write_reg_init_request_data(
	struct rpmi_test_scenario *scene,
	struct rpmi_test *test,
	void *data, rpmi_uint16_t max_data_len)
{
	rpmi_uint32_t *d = (rpmi_uint32_t *)data;

	d[0] = rpmi_to_xe32(true, TEST_RAS_EINJ_REG_ID_0);
	d[1] = rpmi_to_xe32(true, TEST_RAS_EINJ_REG_WRITE_LO);
	d[2] = rpmi_to_xe32(true, TEST_RAS_EINJ_REG_WRITE_HI);

	return 3 * sizeof(rpmi_uint32_t);
}

static rpmi_uint16_t test_be_einj_read_reg_init_request_data(
	struct rpmi_test_scenario *scene,
	struct rpmi_test *test,
	void *data, rpmi_uint16_t max_data_len)
{
	rpmi_uint32_t *d = (rpmi_uint32_t *)data;

	d[0] = rpmi_to_xe32(true, TEST_RAS_EINJ_REG_ID_0);

	return sizeof(rpmi_uint32_t);
}

static rpmi_uint16_t test_be_einj_read_reg_init_expected_data(
	struct rpmi_test_scenario *scene,
	struct rpmi_test *test,
	void *data, rpmi_uint16_t max_data_len)
{
	rpmi_uint32_t *d = (rpmi_uint32_t *)data;

	d[0] = rpmi_to_xe32(true, RPMI_SUCCESS);
	d[1] = rpmi_to_xe32(true, TEST_RAS_EINJ_REG_WRITE_LO);
	d[2] = rpmi_to_xe32(true, TEST_RAS_EINJ_REG_WRITE_HI);

	return 3 * sizeof(rpmi_uint32_t);
}

static struct rpmi_test_scenario scenario_ras_be = {
	.name = "RAS Agent Service Group (big-endian)",
	.shm_size = RPMI_SHM_SZ,
	.slot_size = RPMI_SLOT_SIZE,
	.max_num_groups = RPMI_SRVGRP_ID_MAX_COUNT,
	.priv = NULL,

	.init = test_ras_be_scenario_init,
	.cleanup = test_scenario_default_cleanup,

	.num_tests = 3,
	.tests = {
		{
			.name = "BE: GET ERR SRCS ID LIST (start_index=0, IDs byte-swapped)",
			.attrs = {
				.servicegroup_id = RPMI_SRVGRP_RAS_AGENT,
				.service_id = RPMI_RAS_SRV_GET_ERR_SRCS_ID_LIST,
				.flags = RPMI_MSG_NORMAL_REQUEST,
				.request_data = get_err_srcs_list_reqdata_start0,
				.request_data_len = sizeof(get_err_srcs_list_reqdata_start0),
			},
			.init_request_data = test_init_request_data_from_attrs,
			.init_expected_data = test_be_id_list_init_expected_data,
		},
		{
			.name = "BE: EINJ WRITE REG (64-bit value byte-swapped)",
			.attrs = {
				.servicegroup_id = RPMI_SRVGRP_RAS_AGENT,
				.service_id = RPMI_RAS_SRV_EINJ_WRITE_REG,
				.flags = RPMI_MSG_NORMAL_REQUEST,
				.expected_data = einj_write_reg_expdata_success,
				.expected_data_len = sizeof(einj_write_reg_expdata_success),
			},
			.init_request_data = test_be_einj_write_reg_init_request_data,
			.init_expected_data = test_init_expected_data_from_attrs,
		},
		{
			.name = "BE: EINJ READ REG (64-bit value byte-swapped)",
			.attrs = {
				.servicegroup_id = RPMI_SRVGRP_RAS_AGENT,
				.service_id = RPMI_RAS_SRV_EINJ_READ_REG,
				.flags = RPMI_MSG_NORMAL_REQUEST,
			},
			.init_request_data = test_be_einj_read_reg_init_request_data,
			.init_expected_data = test_be_einj_read_reg_init_expected_data,
		},
	},
};

int main(int argc, char *argv[])
{
	int rc = 0;

	printf("Test RAS Agent Service Group\n");
	rc |= test_scenario_execute(&scenario_ras_default);
	rc |= test_scenario_execute(&scenario_ras_smode);
	rc |= test_scenario_execute(&scenario_ras_notsupp);
	rc |= test_scenario_execute(&scenario_ras_be);
	return rc;
}
