/* sidecar.h -- an external vision encoder (Brilliance: BRILLIANCE_VISION_SIDECAR).
 *
 * The Qwen4 container's tower is bit-identical to the BF16 `mmproj-BF16.gguf` the Qwen3-VL
 * readers ship (Projektmappe/Coder/VISION-OFFLOAD-RTX3080TI.md, P0). With this switch the engine
 * declares the media path but no tower and no encoder arena, and runs a Qwen3-VL-compatible
 * reader (Strata's `strata-vision`, which speaks `SVE1`) on the image bytes a request carried.
 * The AMD cards keep their VRAM for the trunk and the KV cache; the text graph is unchanged, and
 * the rows land in the item exactly where a native encoder pass would have put them.
 *
 * Nothing here runs unless the switch is set; without it the engine is stock.
 */
#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace rad {
namespace mm {

/* True when BRILLIANCE_VISION_SIDECAR and BRILLIANCE_VISION_MMPROJ name existing files. */
bool vision_sidecar_enabled();

/* Asks a running encode to give up (engine shutdown): the pump's thread joins promptly instead
 * of waiting out an image's deadline. The worker is restarted on the next picture. */
void vision_sidecar_abort();

/* Unique generation after each worker READY; zero before READY and after stop. */
uint64_t vision_sidecar_generation();

/* One line for the startup report: the worker and the pass limit, or why it is off. */
std::string vision_sidecar_status();

/* The rows per picture the worker's `--max-tokens` allows (max_pixels = tokens * 1024). */
int64_t vision_sidecar_max_tokens();

/* Encodes one picture (PNG/JPEG/BMP/GIF/WebP bytes, as the request carried them) and returns its
 * rows as host bf16 [h*w][n_embd]. `max_tokens` is the caller's pass limit in image tokens (the
 * engine's max-patches / merge, so the worker's grid matches the item's own); `gh`/`gw` receive the
 * worker's token grid, which the caller checks against the item's geometry. RAD_OK, or an error
 * and `why`. */
int vision_sidecar_encode(const std::vector<uint8_t>& img, int64_t n_embd, int64_t max_tokens,
                          std::vector<uint16_t>* rows, int32_t* gh, int32_t* gw,
                          std::string* why);

class VisionCache;
struct VisionCacheKey;

/* Encode or reuse validated host rows; the caller must still check its Item's row count.
 * A cache hit never calls the worker, and a failed or wrong-grid encode is never inserted. */
int vision_sidecar_cached_encode(VisionCache& cache, const VisionCacheKey& key,
                                 const std::vector<uint8_t>& img, std::vector<uint16_t>* rows,
                                 bool* hit, std::string* why);

}  /* namespace mm */
}  /* namespace rad */
