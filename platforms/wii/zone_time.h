/*
 * Replay zone timing. Packet decryption and guest Present both hold the guest
 * lock.
 */
#pragma once
#include <stddef.h>
#include <stdint.h>

extern int xi_zone_time_on, xi_zone_time_pending, xi_zone_sample_only;
void xi_zone_time_packet(uint16_t id, const uint8_t *packet, size_t len,
			 uint64_t receipt_ms);
void xi_zone_time_present(uint32_t frame, uint32_t frame_draws);
/* Pass the cumulative character draw count at the end of each frame. */
void xi_zone_sample(uint64_t now_ns, uint64_t char_draws);
/* The watchdog reads this outside the guest lock. Zero while loading. */
int xi_zone_visible(void);
/*
 * gxworld.c: monotonic low words, including counts already reported by the
 * windowed logs.
 */
void gxworld_zone_counts(uint32_t *picks, uint32_t *lists);
