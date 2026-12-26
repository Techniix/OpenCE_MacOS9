/*
OLD_CARD_DETAIL.C

What the renderer for old cards (port/retro_gl) leaves the game to draw.

Always left out is what would only be drawn into textures, which these cards
do not do, or from them: the mirrors, the sun's rays, the screen effects and
the drifting layers of the fog (its colors stay). The objects' shadows are
drawn by the processor (port/retro_gl/src/retro_effects.c), but at low detail.

Then, by display.old_card_detail, the passes over a level that slow machines
do best without, dimmest first.
*/

#include "cseries.h"
#include "rasterizer/rasterizer_console_vars.h"
#include "render/render.h"

/* ---------- globals */

extern boolean render_shadows;
extern boolean models_two_sided_at_once;
extern boolean models_simplest_first;

static boolean reflections_indoors_only = FALSE;

/* ---------- public code */

/* detail: 2 all, 1 reduced, 0 low; again when it changes (the benchmark) */
void old_card_detail_apply(int detail)
{
	render_shadows = detail > 0;
	rasterizer_debug_options.draw_environment_shadows = detail > 0;
	/* (the picture is softened as it is made) */
	rasterizer_debug_options.shadow_convolution_enabled = FALSE;
	rasterizer_debug_options.draw_environment_fog_screen = FALSE;
	rasterizer_debug_options.draw_environment_reflection_mirrors = FALSE;
	rasterizer_debug_options.lens_flare_sun_glow_enabled = FALSE;
	rasterizer_debug_options.screen_effects_enabled = FALSE;
	models_two_sided_at_once = detail < 2;
	rasterizer_debug_options.draw_environment_specular_lights = detail > 1;
	rasterizer_debug_options.draw_environment_specular_lightmaps = detail > 1;
	models_simplest_first = detail < 1;
	rasterizer_debug_options.draw_environment_diffuse_lights = detail > 0;
	rasterizer_debug_options.draw_detail_objects = detail > 0;
	/* (what the walls mirror stays: it is most of the light there is in the
	Covenant's ships; at low detail, where no sky is seen:
	old_card_detail_frame) */
	reflections_indoors_only = detail < 1;
	rasterizer_debug_options.draw_environment_reflection_lightmap_masks = TRUE;
	rasterizer_debug_options.draw_environment_reflections = TRUE;
}

/* after each frame, for the next */
void old_card_detail_frame(void)
{
	if (reflections_indoors_only)
	{
		boolean drawn = render.visible_sky_index == NONE;

		rasterizer_debug_options.draw_environment_reflection_lightmap_masks = drawn;
		rasterizer_debug_options.draw_environment_reflections = drawn;
	}
}
