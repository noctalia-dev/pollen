#ifndef UMBRIELFX_RENDER_PASS_OPTIMIZED_BLUR_H
#define UMBRIELFX_RENDER_PASS_OPTIMIZED_BLUR_H

#include <stdbool.h>
#include <wlr/render/color.h>

struct fx_framebuffer;
struct fx_gles_render_pass;

// The display's optimized blur, set aside while a capture uses its own.
struct fx_optimized_blur_backup {
  struct fx_framebuffer* blurred;
  struct fx_framebuffer* unblurred;
  int source_width;
  int source_height;
  bool valid;
  enum wlr_color_transfer_function sdr_tf;
};

// Gives the pass an empty optimized blur, leased from the scratch pool, until fx_pass_end_private_optimized_blur.
// `unblurred` also leases the copy that partial-strength consumers blur again. Returns false and changes nothing when
// a lease fails, which marks the pass's effects failed.
bool fx_pass_begin_private_optimized_blur(
    struct fx_gles_render_pass* pass, bool unblurred, struct fx_optimized_blur_backup* backup
);
void fx_pass_end_private_optimized_blur(
    struct fx_gles_render_pass* pass, const struct fx_optimized_blur_backup* backup
);

// Whether a consumer drawing into the pass target can sample the output's optimized blur. The target's origin in the
// cached buffer comes back in out_x and out_y; `reblur` is for a consumer that blurs the saved unblurred copy again,
// which needs a target aligned with it.
bool fx_optimized_blur_sampleable(const struct fx_gles_render_pass* pass, bool reblur, int* out_x, int* out_y);

#endif
