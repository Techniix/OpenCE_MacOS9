/*
NET_ORDER.C

The network's byte order.

The messages of the Xbox game go through its data packets
(source/memory/data_packets.c), which put every number most significant byte
first: as a PowerPC has them. The distributed netcode's
(port/linux/NETCODE.md) and a few records in the game's own messages are sent
as they lie in memory, which was a PC's on every machine until this one. So
that a Mac plays with PCs, and with any other build of the same network
version, what it sends of those is turned to a PC's order as it leaves, and
what comes is turned to its own before anything reads it.

Everything goes by one road each way: the four sends of
network_server_message_handler.c and network_game_globals.c, which copy the
message anyway, and the places a message of the kind is received. Where the
numbers are is in net_layouts.h, which net_layouts.py takes from the game's
own structures; the two kinds of entry that are packed (a unit's state and a
player's relayed input) are followed here, as network_distributed.c reads
them.

A message that is not as it should be is turned as far as it goes: what reads
it refuses it by its size, as on a PC.
*/

#include "cseries.h"
#include "game/game_engine.h"
#include "infection.h"
#include "network_distributed.h"
#include "networking/network_game_manager.h"

#include "../include/net_layouts.h"
#include "../include/net_order.h"

#ifdef HALO_BIG_ENDIAN

/* ---------- constants */

/* as network_distributed.c packs a unit's state */
enum
{
	_order_unit_alive_bit = 0,
	_order_unit_placed_bit = 1,
	_order_unit_predicted_bit = 7,

	_order_part_riding_bit = 0,
	_order_part_up_bit,
	_order_part_damage_bit,
	_order_part_powerups_bit,
	_order_part_camouflage_bit,
	_order_part_killer_bit,
	_order_part_scripted_pose_bit,
	_order_part_deck_bit,

	/* (these two are read past, whatever is in them) */
	ORDER_SCRIPTED_POSE_SIZE = 5 * 6,
	ORDER_DECK_SIZE = 28,
};

/* ---------- structures */

/* where the numbers are in a kind of message: in what it begins with, and in
each of the entries after it */
struct order_layout
{
	byte type;
	byte const *first;
	short first_size;
	byte const *entry;
	short entry_size;
};

/* ---------- globals */

/* (messages of nothing but words) */
static byte const order_layout_words[] = { 1,2, 0 };

#define ENTRIES(type, structure) { type, NULL, 0, layout_##structure, SIZE_##structure }
#define FIRST(type, structure) { type, layout_##structure, SIZE_##structure, NULL, 0 }

static struct order_layout const order_layouts[] =
{
	ENTRIES(_distributed_message_player_statistics, distributed_player_statistics),
	ENTRIES(_distributed_message_inventories, distributed_inventory),
	ENTRIES(_distributed_message_object_changes, distributed_object_change),
	ENTRIES(_distributed_message_object_states, distributed_object_state),
	ENTRIES(_distributed_message_damage_events, distributed_damage_event),
	ENTRIES(_distributed_message_hit_reports, distributed_hit_report),
	ENTRIES(_distributed_message_vehicle_prediction, distributed_object_state),
	ENTRIES(_distributed_message_pickups, distributed_pickup),
	ENTRIES(_distributed_message_player_inputs, distributed_player_input),
	ENTRIES(_distributed_message_pings, distributed_player_ping),
	ENTRIES(_distributed_message_actor_states, distributed_actor_state),
	ENTRIES(_distributed_message_structure_bsp, distributed_structure_bsp),
	ENTRIES(_distributed_message_coop_presentation, distributed_coop_presentation),
	ENTRIES(_distributed_message_coop_device_groups, distributed_coop_device_group),
	ENTRIES(_distributed_message_coop_object_names, distributed_coop_object_names),
	ENTRIES(_distributed_message_coop_events, distributed_coop_event),
	ENTRIES(_distributed_message_coop_object_transforms, distributed_coop_object_transform),
	ENTRIES(_distributed_message_actor_damage, distributed_actor_damage),
	ENTRIES(_distributed_message_coop_object_looks, distributed_coop_object_look),
	ENTRIES(_distributed_message_damage_animations, distributed_damage_animation),
	ENTRIES(_distributed_message_coop_screen_effect, rasterizer_screen_effect_port_state),
	ENTRIES(_distributed_message_coop_device_states, distributed_coop_device_state),
	/* (voices: the sound after it is bytes) */
	FIRST(_distributed_message_voice_up, distributed_voice_up),
	FIRST(_distributed_message_voice_down, distributed_voice_down),
	FIRST(_distributed_message_voice_config, distributed_voice_config),
	FIRST(_distributed_message_map_share_request, distributed_map_share_request),
	{ _distributed_message_map_share_offer, NULL, SIZE_distributed_map_share_offer,
		layout_distributed_map_share_offer_file, SIZE_distributed_map_share_offer_file },
	{ _distributed_message_map_share_sources, NULL, SIZE_distributed_map_share_sources,
		layout_distributed_map_share_source, SIZE_distributed_map_share_source },
	FIRST(_distributed_message_map_share_progress, distributed_map_share_progress),
	{ _distributed_message_aim_assist_policy, NULL, 0, order_layout_words, 2 },
	{ _distributed_message_shield_effects, NULL, 0, order_layout_words, 2 },
	ENTRIES(_distributed_message_fire_origins, distributed_fire_origin),
	/* (the rest is text and bytes: the notice, the clients' identities and
	builds, the chat, the votes) */
};

/* ---------- private code */

/* count numbers of width bytes each, turned; what is past end is left */
static byte *order_turn(
	byte *data,
	byte const *end,
	long count,
	short width)
{
	byte swapped;

	if (width == 1)
		return data + count;
	for (; count > 0 && data + width <= end; count--, data += width)
	{
		if (width == 2)
		{
			swapped = data[0], data[0] = data[1], data[1] = swapped;
		}
		else
		{
			swapped = data[0], data[0] = data[3], data[3] = swapped;
			swapped = data[1], data[1] = data[2], data[2] = swapped;
		}
	}
	/* (a number not whole: nothing after it is) */
	return count > 0 ? (byte *)end : data;
}

static byte *order_apply(
	byte *data,
	byte const *end,
	byte const *layout)
{
	for (; layout[0] && data < end; layout += 2)
		data = order_turn(data, end, layout[0], layout[1]);
	return data;
}

/* a unit's state (distributed_unit_state_write): its bytes say which parts
it has, the same either way */
static byte *order_unit_state(
	byte *data,
	byte const *end)
{
	byte flags, parts;

	if (end - data < 3)
		return (byte *)end;
	flags = data[1];
	parts = data[2];
	data += 3;
	if (!TEST_FLAG(flags, _order_unit_alive_bit))
		return data + (TEST_FLAG(parts, _order_part_killer_bit) ? 1 : 0);
	data = order_turn(data, end, 1, 4);
	if (TEST_FLAG(parts, _order_part_riding_bit))
	{
		data = order_turn(data, end, 1, 4);
		data = order_turn(data, end, 1, 2);
	}
	if (TEST_FLAG(flags, _order_unit_placed_bit))
	{
		data = order_turn(data, end, 3, 4);
		data = order_turn(data, end, TEST_FLAG(parts, _order_part_up_bit) ? 9 : 6, 2);
	}
	if (TEST_FLAG(parts, _order_part_deck_bit))
		data += ORDER_DECK_SIZE;
	if (TEST_FLAG(flags, _order_unit_predicted_bit))
		data = order_turn(data, end, 1, 2);
	data = order_turn(data, end, 2, 2);
	if (TEST_FLAG(parts, _order_part_damage_bit))
		data = order_turn(data, end, 4, 2);
	if (TEST_FLAG(parts, _order_part_powerups_bit))
		data = order_turn(data, end, NUMBER_OF_PLAYER_POWERUPS, 2);
	return data + (TEST_FLAG(parts, _order_part_camouflage_bit) ? 2 : 0) +
		(TEST_FLAG(parts, _order_part_scripted_pose_bit) ? ORDER_SCRIPTED_POSE_SIZE : 0);
}

/* a player's input as the host ran it (distributed_relayed_action_write) */
static byte *order_relayed_action(
	byte *data,
	byte const *end)
{
	byte parts;
	short count = 1;

	if (end - data < 14)
		return (byte *)end;
	parts = data[1];
	order_turn(data + 5, end, 2, 2);
	for (; parts; parts &= parts - 1)
		count++;
	return order_turn(data + 12, end, count, 2);
}

/* the game type's state (game_engine_write_network_state): whether the game
is over, and one record, known by the game type and its size */
static void order_game_state(
	byte *data,
	byte const *end)
{
	long size;

	data = order_turn(data, end, 1, 4);
	size = end - data;
	switch (game_engine_running() ? game_engine_get_variant()->game_engine_index : NONE)
	{
	case game_engine_ctf:
		if (size == SIZE_ctf_network_state)
			order_apply(data, end, layout_ctf_network_state);
		break;
	case game_engine_slayer:
		if (infection_enabled())
		{
			if (size == SIZE_distributed_infection_state)
				order_apply(data, end, layout_distributed_infection_state);
		}
		else if (size == SIZE_slayer_network_state)
		{
			order_apply(data, end, layout_slayer_network_state);
		}
		break;
	case game_engine_oddball:
		if (size == SIZE_oddball_network_state)
			order_apply(data, end, layout_oddball_network_state);
		break;
	case game_engine_king:
		if (size == SIZE_king_globals || size == SIZE_king_globals + SIZE_king_extra_hills_network_state)
		{
			data = order_apply(data, end, layout_king_globals);
			order_apply(data, end, layout_king_extra_hills_network_state);
		}
		break;
	case game_engine_race:
		if (size == SIZE_race_network_state)
			order_apply(data, end, layout_race_network_state);
		break;
	}
}

/* what a message of the type has past its header */
static void order_entries(
	byte type,
	short count,
	byte *data,
	byte const *end)
{
	short index;

	switch (type)
	{
	case _distributed_message_player_prediction:
	case _distributed_message_unit_states:
		for (; count > 0 && data < end; count--)
			data = order_unit_state(data, end);
		return;
	case _distributed_message_relayed_actions:
		data = order_turn(data, end, 1, 4);
		for (; count > 0 && data < end; count--)
			data = order_relayed_action(data, end);
		return;
	case _distributed_message_game_state:
		order_game_state(data, end);
		return;
	}
	for (index = 0; index < NUMBEROF(order_layouts); index++)
	{
		struct order_layout const *layout = &order_layouts[index];

		if (layout->type != type)
			continue;
		if (layout->first)
			order_apply(data, end, layout->first);
		data += layout->first_size;
		if (layout->entry)
		{
			for (; end - data >= layout->entry_size; data += layout->entry_size)
				order_apply(data, end, layout->entry);
		}
		return;
	}
}

/* (the header's two numbers are the last of it) */
typedef char net_order_header_assert[
	offsetof(struct distributed_message_header, checkpoint_epoch) == offsetof(struct distributed_message_header, game_time) + 4 &&
		sizeof(struct distributed_message_header) == offsetof(struct distributed_message_header, checkpoint_epoch) + 4 ? 1 : -1];

/* ---------- public code */

void net_order_message(
	void *message,
	long size,
	boolean to_wire)
{
	struct distributed_message_header *header = (struct distributed_message_header *)message;
	byte *data = (byte *)message + sizeof(*header);
	byte const *end = (byte *)message + size;

	if (size < (long)sizeof(*header))
		return;
	order_turn((byte *)&header->game_time, end, 2, sizeof(header->game_time));
	if (header->type != _distributed_message_batch)
	{
		order_entries(header->type, header->count, data, end);
		return;
	}
	/* a tick's messages in one: each its length, its header but for its
	message header, and its entries */
	while (end - data >= (long)sizeof(word))
	{
		word length;

		if (to_wire)
			csmemcpy(&length, data, sizeof(length));
		order_turn(data, end, 1, sizeof(length));
		if (!to_wire)
			csmemcpy(&length, data, sizeof(length));
		data += sizeof(length);
		if (length > end - data || length < sizeof(*header) - sizeof(message_header))
			break;
		order_turn(data + 2, end, 2, sizeof(header->game_time));
		order_entries(data[0], data[1], data + sizeof(*header) - sizeof(message_header), data + length);
		data += length;
	}
}

void net_order_advertisement(
	void *advertisement)
{
	order_apply((byte *)advertisement, (byte *)advertisement + SIZE_message_server_game_advertise,
		layout_message_server_game_advertise);
}

typedef char net_order_game_size_assert[sizeof(struct network_game) == SIZE_network_game ? 1 : -1];

void net_order_game(
	struct network_game *game,
	boolean to_wire)
{
	long engine = game->variant.game_engine_index;

	order_apply((byte *)game, (byte *)(game + 1), layout_network_game);
	if (!to_wire)
		engine = game->variant.game_engine_index;
	/* (a race's rules begin with a number, where the others' have bytes) */
	if (engine == game_engine_race)
	{
		order_turn((byte *)&game->variant.game_engine_variant.race.race_type, (byte *)(game + 1), 1,
			sizeof(game->variant.game_engine_variant.race.race_type));
	}
}

#endif
