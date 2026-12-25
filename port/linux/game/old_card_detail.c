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

/* ---------- globals */

extern boolean render_shadows;
extern boolean models_two_sided_at_once;
extern boolean models_simplest_first;

/* ---------- public code */

/* detail: 2 all, 1 reduced, 0 low */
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
	if (detail < 2)
	{
		models_two_sided_at_once = TRUE;
		rasterizer_debug_options.draw_environment_specular_lights = FALSE;
		rasterizer_debug_options.draw_environment_specular_lightmaps = FALSE;
		/* (what the walls mirror stays: it is most of the light there is in
		the Covenant's ships) */
	}
	if (detail < 1)
	{
		models_simplest_first = TRUE;
		rasterizer_debug_options.draw_environment_diffuse_lights = FALSE;
		rasterizer_debug_options.draw_detail_objects = FALSE;
	}
}
