/*
 * Copyright (c) 2026 Evlers
 *
 * SPDX-License-Identifier: Apache-2.0
 *
 * suniv DMA memory-to-memory smoke test.
 *
 * Exercises single-block copies, a block larger than the NDMA 128 KiB limit
 * (the driver splits it), and a four-block scatter-gather list. The callback
 * is triggered from the DMA IRQ; the shell commands wait for it and verify
 * the copied data.
 */

#include <stdlib.h>
#include <string.h>

#include <zephyr/cache.h>
#include <zephyr/device.h>
#include <zephyr/devicetree.h>
#include <zephyr/drivers/dma.h>
#include <zephyr/kernel.h>
#include <zephyr/shell/shell.h>
#include <zephyr/sys/util.h>

#define DMA_TEST_SIZE   (256U * 1024U)
#define DMA_SG_BLOCKS   4U
#define DMA_SG_BLOCK_SZ 1024U

static const struct device *const dma_dev = DEVICE_DT_GET(DT_NODELABEL(dma));
static K_SEM_DEFINE(dma_done, 0, 1);

static __aligned(32) uint8_t dma_src[DMA_TEST_SIZE];
static __aligned(32) uint8_t dma_dst[DMA_TEST_SIZE];
static __aligned(32) uint8_t dma_sg_dst[DMA_SG_BLOCKS][DMA_SG_BLOCK_SZ];

static void dma_callback(const struct device *dev, void *user_data, uint32_t channel, int status)
{
	ARG_UNUSED(dev);
	ARG_UNUSED(user_data);
	ARG_UNUSED(channel);
	ARG_UNUSED(status);

	k_sem_give(&dma_done);
}

static size_t cache_round(size_t size)
{
	return ROUND_UP(size, 32U);
}

static int cmd_dma_copy(const struct shell *sh, size_t argc, char **argv)
{
	size_t size = 256U;
	uint32_t channel = 0U;
	struct dma_block_config block = {0};
	struct dma_config config = {0};
	int ret;

	if (argc > 1) {
		size = (size_t)strtoul(argv[1], NULL, 0);
	}
	if (argc > 2) {
		channel = (uint32_t)strtoul(argv[2], NULL, 0);
	}
	if (size == 0U || size > sizeof(dma_src)) {
		shell_error(sh, "size must be 1..%u", (unsigned int)sizeof(dma_src));
		return -EINVAL;
	}
	if (channel > 7U) {
		shell_error(sh, "channel must be 0..7 (0-3 NDMA, 4-7 DDMA)");
		return -EINVAL;
	}

	if (!device_is_ready(dma_dev)) {
		shell_error(sh, "DMA device not ready");
		return -ENODEV;
	}

	for (size_t i = 0U; i < size; i++) {
		dma_src[i] = (uint8_t)(i * 3U + 1U);
	}
	memset(dma_dst, 0, size);

#if defined(CONFIG_CACHE_MANAGEMENT)
	sys_cache_data_flush_range(dma_src, cache_round(size));
	sys_cache_data_invd_range(dma_dst, cache_round(size));
#endif

	block.source_address = (uint32_t)(uintptr_t)dma_src;
	block.dest_address = (uint32_t)(uintptr_t)dma_dst;
	block.block_size = size;
	block.source_addr_adj = DMA_ADDR_ADJ_INCREMENT;
	block.dest_addr_adj = DMA_ADDR_ADJ_INCREMENT;

	config.channel_direction = MEMORY_TO_MEMORY;
	config.source_data_size = 1U;
	config.dest_data_size = 1U;
	config.source_burst_length = 1U;
	config.dest_burst_length = 1U;
	config.block_count = 1U;
	config.head_block = &block;
	config.dma_callback = dma_callback;

	k_sem_reset(&dma_done);
	ret = dma_config(dma_dev, channel, &config);
	if (ret != 0) {
		shell_error(sh, "dma_config failed: %d", ret);
		return ret;
	}

	ret = dma_start(dma_dev, channel);
	if (ret != 0) {
		shell_error(sh, "dma_start failed: %d", ret);
		return ret;
	}

	ret = k_sem_take(&dma_done, K_MSEC(1000));
	if (ret != 0) {
		shell_error(sh, "DMA timeout");
		return ret;
	}

#if defined(CONFIG_CACHE_MANAGEMENT)
	sys_cache_data_invd_range(dma_dst, cache_round(size));
#endif

	if (memcmp(dma_src, dma_dst, size) != 0) {
		shell_error(sh, "DMA copy mismatch (%u bytes)", (unsigned int)size);
		return -EIO;
	}

	shell_print(sh, "DMA copy OK: %u bytes, channel %u", (unsigned int)size, channel);

	return 0;
}

SHELL_CMD_ARG_REGISTER(dma_copy, NULL, "Memory-to-memory DMA copy test: dma_copy [size] [channel]",
		       cmd_dma_copy, 1, 2);

static int cmd_dma_sg(const struct shell *sh, size_t argc, char **argv)
{
	uint32_t channel = 0U;
	struct dma_block_config blocks[DMA_SG_BLOCKS] = {0};
	struct dma_config config = {0};
	size_t total = DMA_SG_BLOCKS * DMA_SG_BLOCK_SZ;
	int ret;

	if (argc > 1) {
		channel = (uint32_t)strtoul(argv[1], NULL, 0);
	}
	if (channel > 7U) {
		shell_error(sh, "channel must be 0..7 (0-3 NDMA, 4-7 DDMA)");
		return -EINVAL;
	}
	if (!device_is_ready(dma_dev)) {
		shell_error(sh, "DMA device not ready");
		return -ENODEV;
	}

	for (size_t i = 0U; i < total; i++) {
		dma_src[i] = (uint8_t)(i * 5U + 3U);
	}
	memset(dma_sg_dst, 0, sizeof(dma_sg_dst));

#if defined(CONFIG_CACHE_MANAGEMENT)
	sys_cache_data_flush_range(dma_src, ROUND_UP(total, 32U));
	sys_cache_data_invd_range(dma_sg_dst, sizeof(dma_sg_dst));
#endif

	for (uint32_t i = 0U; i < DMA_SG_BLOCKS; i++) {
		blocks[i].source_address = (uint32_t)(uintptr_t)&dma_src[i * DMA_SG_BLOCK_SZ];
		blocks[i].dest_address = (uint32_t)(uintptr_t)dma_sg_dst[i];
		blocks[i].block_size = DMA_SG_BLOCK_SZ;
		blocks[i].source_addr_adj = DMA_ADDR_ADJ_INCREMENT;
		blocks[i].dest_addr_adj = DMA_ADDR_ADJ_INCREMENT;
		if (i + 1U < DMA_SG_BLOCKS) {
			blocks[i].next_block = &blocks[i + 1U];
		}
	}

	config.channel_direction = MEMORY_TO_MEMORY;
	config.source_data_size = 1U;
	config.dest_data_size = 1U;
	config.source_burst_length = 1U;
	config.dest_burst_length = 1U;
	config.block_count = DMA_SG_BLOCKS;
	config.head_block = blocks;
	config.dma_callback = dma_callback;

	k_sem_reset(&dma_done);
	ret = dma_config(dma_dev, channel, &config);
	if (ret != 0) {
		shell_error(sh, "dma_config failed: %d", ret);
		return ret;
	}
	ret = dma_start(dma_dev, channel);
	if (ret != 0) {
		shell_error(sh, "dma_start failed: %d", ret);
		return ret;
	}
	ret = k_sem_take(&dma_done, K_MSEC(1000));
	if (ret != 0) {
		shell_error(sh, "DMA timeout");
		return ret;
	}

#if defined(CONFIG_CACHE_MANAGEMENT)
	sys_cache_data_invd_range(dma_sg_dst, sizeof(dma_sg_dst));
#endif

	for (uint32_t i = 0U; i < DMA_SG_BLOCKS; i++) {
		if (memcmp(&dma_src[i * DMA_SG_BLOCK_SZ], dma_sg_dst[i], DMA_SG_BLOCK_SZ) != 0) {
			shell_error(sh, "DMA SG block %u mismatch", i);
			return -EIO;
		}
	}

	shell_print(sh, "DMA SG OK: %u blocks x %u bytes, channel %u", DMA_SG_BLOCKS,
		    DMA_SG_BLOCK_SZ, channel);

	return 0;
}

SHELL_CMD_ARG_REGISTER(dma_sg, NULL, "DMA scatter-gather test: dma_sg [channel]", cmd_dma_sg, 1, 1);
