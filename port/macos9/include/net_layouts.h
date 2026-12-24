/*
NET_LAYOUTS.H

Written by port/macos9/tools/net_layouts.py: do not change it by hand.

Where the numbers are in the netcode's messages (net_order.c): pairs of
bytes, how many and how wide, ended by a zero.
*/

#define SIZE_distributed_player_statistics 64
static unsigned char const layout_distributed_player_statistics[] =
{
	19,2, 2,1, 3,4, 5,2, 2,1, 0
};

#define SIZE_distributed_player_ping 4
static unsigned char const layout_distributed_player_ping[] =
{
	2,1, 1,2, 0
};

#define SIZE_distributed_player_input 52
static unsigned char const layout_distributed_player_input[] =
{
	4,1, 8,4, 8,2, 0
};

#define SIZE_distributed_pickup 8
static unsigned char const layout_distributed_pickup[] =
{
	2,1, 1,2, 1,4, 0
};

#define SIZE_distributed_structure_bsp 4
static unsigned char const layout_distributed_structure_bsp[] =
{
	2,2, 0
};

#define SIZE_distributed_object_change 132
static unsigned char const layout_distributed_object_change[] =
{
	4,1, 2,4, 2,2, 27,4, 8,1, 0
};

#define SIZE_distributed_object_state 44
static unsigned char const layout_distributed_object_state[] =
{
	1,4, 2,1, 1,2, 3,4, 12,2, 0
};

#define SIZE_distributed_inventory 64
static unsigned char const layout_distributed_inventory[] =
{
	1,4, 4,1, 4,4, 20,2, 0
};

#define SIZE_distributed_damage_animation 8
static unsigned char const layout_distributed_damage_animation[] =
{
	1,4, 1,2, 2,1, 0
};

#define SIZE_distributed_damage_event 108
static unsigned char const layout_distributed_damage_event[] =
{
	4,1, 3,4, 2,1, 1,2, 13,4, 2,2, 5,4, 4,2, 1,4, 0
};

#define SIZE_distributed_hit_report 108
static unsigned char const layout_distributed_hit_report[] =
{
	3,4, 2,1, 1,2, 13,4, 2,2, 6,4, 3,2, 2,1, 1,4, 0
};

#define SIZE_distributed_fire_origin 8
static unsigned char const layout_distributed_fire_origin[] =
{
	2,1, 3,2, 0
};

#define SIZE_distributed_actor_state 88
static unsigned char const layout_distributed_actor_state[] =
{
	2,4, 1,2, 6,1, 1,2, 6,1, 10,2, 2,4, 1,2, 2,1, 3,4, 9,2, 2,1, 0
};

#define SIZE_distributed_actor_damage 12
static unsigned char const layout_distributed_actor_damage[] =
{
	1,4, 4,2, 0
};

#define SIZE_distributed_coop_presentation 124
static unsigned char const layout_distributed_coop_presentation[] =
{
	4,1, 2,2, 4,4, 7,2, 2,1, 3,4, 5,2, 2,1, 4,4, 2,1, 1,2, 10,4, 0
};

#define SIZE_distributed_coop_event 40
static unsigned char const layout_distributed_coop_event[] =
{
	2,1, 4,2, 2,1, 7,4, 0
};

#define SIZE_distributed_coop_device_group 20
static unsigned char const layout_distributed_coop_device_group[] =
{
	2,2, 2,4, 4,1, 1,4, 0
};

#define SIZE_distributed_coop_object_names 68
static unsigned char const layout_distributed_coop_object_names[] =
{
	2,2, 64,1, 0
};

#define SIZE_distributed_coop_object_transform 36
static unsigned char const layout_distributed_coop_object_transform[] =
{
	2,2, 5,4, 6,2, 0
};

#define SIZE_distributed_coop_object_look 24
static unsigned char const layout_distributed_coop_object_look[] =
{
	2,2, 2,4, 8,1, 1,4, 0
};

#define SIZE_distributed_coop_device_state 20
static unsigned char const layout_distributed_coop_device_state[] =
{
	1,2, 2,1, 4,4, 0
};

#define SIZE_rasterizer_screen_effect_port_state 88
static unsigned char const layout_rasterizer_screen_effect_port_state[] =
{
	6,1, 3,2, 19,4, 0
};

#define SIZE_distributed_voice_up 8
static unsigned char const layout_distributed_voice_up[] =
{
	1,4, 1,2, 2,1, 0
};

#define SIZE_distributed_voice_down 12
static unsigned char const layout_distributed_voice_down[] =
{
	1,4, 1,2, 6,1, 0
};

#define SIZE_distributed_voice_config 12
static unsigned char const layout_distributed_voice_config[] =
{
	1,4, 4,1, 1,2, 2,1, 0
};

#define SIZE_distributed_map_share_request 72
static unsigned char const layout_distributed_map_share_request[] =
{
	64,1, 1,4, 4,1, 0
};

#define SIZE_distributed_map_share_offer 68
/* (all bytes) */

#define SIZE_distributed_map_share_offer_file 40
static unsigned char const layout_distributed_map_share_offer_file[] =
{
	4,1, 1,4, 32,1, 0
};

#define SIZE_distributed_map_share_sources 4
/* (all bytes) */

#define SIZE_distributed_map_share_source 32
static unsigned char const layout_distributed_map_share_source[] =
{
	4,1, 1,4, 24,1, 0
};

#define SIZE_distributed_map_share_progress 12
static unsigned char const layout_distributed_map_share_progress[] =
{
	4,1, 2,4, 0
};

#define SIZE_distributed_chat_line 68
/* (all bytes) */

#define SIZE_distributed_chat_config 4
/* (all bytes) */

#define SIZE_ctf_network_state 56
static unsigned char const layout_ctf_network_state[] =
{
	4,4, 4,1, 5,4, 2,2, 12,1, 0
};

#define SIZE_slayer_network_state 1408
static unsigned char const layout_slayer_network_state[] =
{
	255,4, 1,4, 128,1, 128,2, 0
};

#define SIZE_oddball_network_state 1108
static unsigned char const layout_oddball_network_state[] =
{
	255,4, 17,4, 20,1, 0
};

#define SIZE_race_network_state 2704
static unsigned char const layout_race_network_state[] =
{
	255,4, 132,4, 255,1, 133,1, 255,2, 129,2, 0
};

#define SIZE_king_globals 1436
static unsigned char const layout_king_globals[] =
{
	255,4, 1,4, 128,1, 71,4, 0
};

#define SIZE_king_extra_hills_network_state 20
static unsigned char const layout_king_extra_hills_network_state[] =
{
	5,4, 0
};

#define SIZE_distributed_infection_state 1556
static unsigned char const layout_distributed_infection_state[] =
{
	7,4, 4,1, 2,4, 4,1, 2,4, 4,1, 2,4, 4,1, 2,4, 4,1, 2,4, 4,1, 2,4, 4,1, 2,4, 4,1, 2,4, 4,1, 2,4,
	4,1, 2,4, 4,1, 2,4, 4,1, 2,4, 4,1, 2,4, 4,1, 2,4, 4,1, 2,4, 4,1, 2,4, 4,1, 2,4, 4,1, 2,4, 4,1,
	2,4, 4,1, 2,4, 4,1, 2,4, 4,1, 2,4, 4,1, 2,4, 4,1, 2,4, 4,1, 2,4, 4,1, 2,4, 4,1, 2,4, 4,1, 2,4,
	4,1, 2,4, 4,1, 2,4, 4,1, 2,4, 4,1, 2,4, 4,1, 2,4, 4,1, 2,4, 4,1, 2,4, 4,1, 2,4, 4,1, 2,4, 4,1,
	2,4, 4,1, 2,4, 4,1, 2,4, 4,1, 2,4, 4,1, 2,4, 4,1, 2,4, 4,1, 2,4, 4,1, 2,4, 4,1, 2,4, 4,1, 2,4,
	4,1, 2,4, 4,1, 2,4, 4,1, 2,4, 4,1, 2,4, 4,1, 2,4, 4,1, 2,4, 4,1, 2,4, 4,1, 2,4, 4,1, 2,4, 4,1,
	2,4, 4,1, 2,4, 4,1, 2,4, 4,1, 2,4, 4,1, 2,4, 4,1, 2,4, 4,1, 2,4, 4,1, 2,4, 4,1, 2,4, 4,1, 2,4,
	4,1, 2,4, 4,1, 2,4, 4,1, 2,4, 4,1, 2,4, 4,1, 2,4, 4,1, 2,4, 4,1, 2,4, 4,1, 2,4, 4,1, 2,4, 4,1,
	2,4, 4,1, 2,4, 4,1, 2,4, 4,1, 2,4, 4,1, 2,4, 4,1, 2,4, 4,1, 2,4, 4,1, 2,4, 4,1, 2,4, 4,1, 2,4,
	4,1, 2,4, 4,1, 2,4, 4,1, 2,4, 4,1, 2,4, 4,1, 2,4, 4,1, 2,4, 4,1, 2,4, 4,1, 2,4, 4,1, 2,4, 4,1,
	2,4, 4,1, 2,4, 4,1, 2,4, 4,1, 2,4, 4,1, 2,4, 4,1, 2,4, 4,1, 2,4, 4,1, 2,4, 4,1, 2,4, 4,1, 2,4,
	4,1, 2,4, 4,1, 2,4, 4,1, 2,4, 4,1, 2,4, 4,1, 2,4, 4,1, 2,4, 4,1, 2,4, 4,1, 2,4, 4,1, 2,4, 4,1,
	2,4, 4,1, 2,4, 4,1, 2,4, 4,1, 2,4, 4,1, 2,4, 4,1, 2,4, 4,1, 2,4, 4,1, 2,4, 4,1, 2,4, 4,1, 2,4,
	4,1, 2,4, 4,1, 2,4, 4,1, 2,4, 4,1, 2,4, 4,1, 0
};

#define SIZE_message_server_game_advertise 276
static unsigned char const layout_message_server_game_advertise[] =
{
	52,1, 19,2, 26,1, 1,4, 128,1, 6,2, 16,1, 0
};

#define SIZE_network_game 13200
static unsigned char const layout_network_game[] =
{
	16,2, 1,4, 128,1, 12,2, 1,4, 4,1, 2,4, 4,1, 8,4, 4,1, 3,4, 8,1, 1,2, 6,1, 34,2, 4,1, 32,2, 4,1,
	32,2, 4,1, 32,2, 4,1, 32,2, 4,1, 32,2, 4,1, 32,2, 4,1, 32,2, 4,1, 32,2, 4,1, 32,2, 4,1, 32,2, 4,1,
	32,2, 4,1, 32,2, 4,1, 32,2, 4,1, 32,2, 4,1, 32,2, 4,1, 32,2, 4,1, 32,2, 4,1, 32,2, 4,1, 32,2, 4,1,
	32,2, 4,1, 32,2, 4,1, 32,2, 4,1, 32,2, 4,1, 32,2, 4,1, 32,2, 4,1, 32,2, 4,1, 32,2, 4,1, 32,2, 4,1,
	32,2, 4,1, 32,2, 4,1, 32,2, 4,1, 32,2, 4,1, 32,2, 4,1, 32,2, 4,1, 32,2, 4,1, 32,2, 4,1, 32,2, 4,1,
	32,2, 4,1, 32,2, 4,1, 32,2, 4,1, 32,2, 4,1, 32,2, 4,1, 32,2, 4,1, 32,2, 4,1, 32,2, 4,1, 32,2, 4,1,
	32,2, 4,1, 32,2, 4,1, 32,2, 4,1, 32,2, 4,1, 32,2, 4,1, 32,2, 4,1, 32,2, 4,1, 32,2, 4,1, 32,2, 4,1,
	32,2, 4,1, 32,2, 4,1, 32,2, 4,1, 32,2, 4,1, 32,2, 4,1, 32,2, 4,1, 32,2, 4,1, 32,2, 4,1, 32,2, 4,1,
	32,2, 4,1, 32,2, 4,1, 32,2, 4,1, 32,2, 4,1, 32,2, 4,1, 32,2, 4,1, 32,2, 4,1, 32,2, 4,1, 32,2, 4,1,
	32,2, 4,1, 32,2, 4,1, 32,2, 4,1, 32,2, 4,1, 32,2, 4,1, 32,2, 4,1, 32,2, 4,1, 32,2, 4,1, 32,2, 4,1,
	32,2, 4,1, 32,2, 4,1, 32,2, 4,1, 32,2, 4,1, 32,2, 4,1, 32,2, 4,1, 32,2, 4,1, 32,2, 4,1, 32,2, 4,1,
	32,2, 4,1, 32,2, 4,1, 32,2, 4,1, 32,2, 4,1, 32,2, 4,1, 32,2, 4,1, 32,2, 4,1, 32,2, 4,1, 32,2, 4,1,
	32,2, 4,1, 32,2, 4,1, 32,2, 4,1, 32,2, 4,1, 32,2, 4,1, 32,2, 4,1, 32,2, 4,1, 32,2, 4,1, 32,2, 4,1,
	32,2, 4,1, 32,2, 4,1, 32,2, 4,1, 32,2, 4,1, 32,2, 4,1, 32,2, 4,1, 32,2, 4,1, 32,2, 4,1, 32,2, 4,1,
	32,2, 4,1, 32,2, 4,1, 32,2, 4,1, 32,2, 4,1, 32,2, 4,1, 32,2, 4,1, 32,2, 4,1, 32,2, 4,1, 32,2, 4,1,
	15,2, 4,1, 14,2, 4,1, 14,2, 4,1, 14,2, 4,1, 14,2, 4,1, 14,2, 4,1, 14,2, 4,1, 14,2, 4,1, 14,2, 4,1,
	14,2, 4,1, 14,2, 4,1, 14,2, 4,1, 14,2, 4,1, 14,2, 4,1, 14,2, 4,1, 14,2, 4,1, 14,2, 4,1, 14,2, 4,1,
	14,2, 4,1, 14,2, 4,1, 14,2, 4,1, 14,2, 4,1, 14,2, 4,1, 14,2, 4,1, 14,2, 4,1, 14,2, 4,1, 14,2, 4,1,
	14,2, 4,1, 14,2, 4,1, 14,2, 4,1, 14,2, 4,1, 14,2, 4,1, 14,2, 4,1, 14,2, 4,1, 14,2, 4,1, 14,2, 4,1,
	14,2, 4,1, 14,2, 4,1, 14,2, 4,1, 14,2, 4,1, 14,2, 4,1, 14,2, 4,1, 14,2, 4,1, 14,2, 4,1, 14,2, 4,1,
	14,2, 4,1, 14,2, 4,1, 14,2, 4,1, 14,2, 4,1, 14,2, 4,1, 14,2, 4,1, 14,2, 4,1, 14,2, 4,1, 14,2, 4,1,
	14,2, 4,1, 14,2, 4,1, 14,2, 4,1, 14,2, 4,1, 14,2, 4,1, 14,2, 4,1, 14,2, 4,1, 14,2, 4,1, 14,2, 4,1,
	14,2, 4,1, 14,2, 4,1, 14,2, 4,1, 14,2, 4,1, 14,2, 4,1, 14,2, 4,1, 14,2, 4,1, 14,2, 4,1, 14,2, 4,1,
	14,2, 4,1, 14,2, 4,1, 14,2, 4,1, 14,2, 4,1, 14,2, 4,1, 14,2, 4,1, 14,2, 4,1, 14,2, 4,1, 14,2, 4,1,
	14,2, 4,1, 14,2, 4,1, 14,2, 4,1, 14,2, 4,1, 14,2, 4,1, 14,2, 4,1, 14,2, 4,1, 14,2, 4,1, 14,2, 4,1,
	14,2, 4,1, 14,2, 4,1, 14,2, 4,1, 14,2, 4,1, 14,2, 4,1, 14,2, 4,1, 14,2, 4,1, 14,2, 4,1, 14,2, 4,1,
	14,2, 4,1, 14,2, 4,1, 14,2, 4,1, 14,2, 4,1, 14,2, 4,1, 14,2, 4,1, 14,2, 4,1, 14,2, 4,1, 14,2, 4,1,
	14,2, 4,1, 14,2, 4,1, 14,2, 4,1, 14,2, 4,1, 14,2, 4,1, 14,2, 4,1, 14,2, 4,1, 14,2, 4,1, 14,2, 4,1,
	14,2, 4,1, 14,2, 4,1, 14,2, 4,1, 14,2, 4,1, 14,2, 4,1, 14,2, 4,1, 14,2, 4,1, 14,2, 4,1, 14,2, 4,1,
	14,2, 4,1, 14,2, 4,1, 1,2, 2,4, 4,2, 104,1, 0
};
