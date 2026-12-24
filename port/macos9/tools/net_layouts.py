#!/usr/bin/env python3
"""Writes port/macos9/include/net_layouts.h: the netcode's messages' numbers.

    python3 port/macos9/tools/bench_game.py --net x86
    python3 port/macos9/tools/net_layouts.py            # write it
    python3 port/macos9/tools/net_layouts.py --check    # say whether it is as the game has it

The distributed netcode sends its structures as they lie in a PC's memory
(port/linux/NETCODE.md). A PowerPC has each number in them the other way
round, so port/macos9/src/net_order.c turns them as they leave and arrive,
and needs to know where they are. The compiler's debugging information says:
this reads each structure's from the PC build's (pyelftools).

A layout is pairs of bytes, how many numbers and how wide each is, ended by
a zero.
"""

import argparse
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[3]
OUTPUT = ROOT / "port/macos9/include/net_layouts.h"
PROGRAM = ROOT / "build/macos9/bench/x86/halo"

# structure, and the source file whose it is (some names are used twice)
STRUCTURES = {
    "distributed_player_statistics": "network_distributed.c",
    "distributed_player_ping": "network_distributed.c",
    "distributed_player_input": "network_distributed.c",
    "distributed_pickup": "network_distributed.c",
    "distributed_structure_bsp": "network_distributed.c",
    "distributed_object_change": "network_objects.c",
    "distributed_object_state": "network_objects.c",
    "distributed_inventory": "network_objects.c",
    "distributed_damage_animation": "network_objects.c",
    "distributed_damage_event": "network_damage.c",
    "distributed_hit_report": "network_damage.c",
    "distributed_fire_origin": "network_damage.c",
    "distributed_actor_state": "network_actors.c",
    "distributed_actor_damage": "network_actors.c",
    "distributed_coop_presentation": "network_coop.c",
    "distributed_coop_event": "network_coop.c",
    "distributed_coop_device_group": "network_coop.c",
    "distributed_coop_object_names": "network_coop.c",
    "distributed_coop_object_transform": "network_coop.c",
    "distributed_coop_object_look": "network_coop.c",
    "distributed_coop_device_state": "network_coop.c",
    "rasterizer_screen_effect_port_state": "network_coop.c",
    "distributed_voice_up": "network_voice.c",
    "distributed_voice_down": "network_voice.c",
    "distributed_voice_config": "network_voice.c",
    "distributed_map_share_request": "map_share.c",
    "distributed_map_share_offer": "map_share.c",
    "distributed_map_share_offer_file": "map_share.c",
    "distributed_map_share_sources": "map_share.c",
    "distributed_map_share_source": "map_share.c",
    "distributed_map_share_progress": "map_share.c",
    "distributed_chat_line": "network_chat.c",
    "distributed_chat_config": "network_chat.c",
    "ctf_network_state": "game_engine_ctf.c",
    "slayer_network_state": "game_engine_slayer.c",
    "oddball_network_state": "game_engine_oddball.c",
    "race_network_state": "game_engine_race.c",
    "king_globals": "game_engine_king.c",
    "king_extra_hills_network_state": "game_engine_king.c",
    "distributed_infection_state": "infection.c",
    "message_server_game_advertise": "network_server_message_handler.c",
    "network_game": "network_server_message_handler.c",
}

# unions of numbers of different widths: the member to go by, and why
UNIONS = {
    # its numbers are longs after four bytes, but race's first, which
    # net_order.c turns by the game type
    "game_engine_variant": "ctf",
}

# types already in the network's own order, whoever sends them
BYTES = {"XNADDR"}


class Layouts:
    def __init__(self, program):
        from elftools.elf.elffile import ELFFile
        self.dwarf = ELFFile(open(program, "rb")).get_dwarf_info()
        self.units = {}
        for unit in self.dwarf.iter_CUs():
            name = unit.get_top_DIE().attributes.get("DW_AT_name")
            if name:
                self.units[Path(name.value.decode()).name] = unit

    @staticmethod
    def name(die):
        attribute = die.attributes.get("DW_AT_name")
        return attribute.value.decode() if attribute else ""

    def find(self, name, source):
        for die in self.units[source].iter_DIEs():
            if die.tag == "DW_TAG_structure_type" and self.name(die) == name and "DW_AT_byte_size" in die.attributes:
                return die
        raise SystemExit(f"{source} has no struct {name} (or does not use it)")

    def numbers(self, die, where):
        """[(offset, width)] of a type's numbers"""
        if self.name(die) in BYTES:
            return []
        if die.tag in ("DW_TAG_typedef", "DW_TAG_const_type", "DW_TAG_volatile_type"):
            return self.numbers(die.get_DIE_from_attribute("DW_AT_type"), where)
        if die.tag in ("DW_TAG_base_type", "DW_TAG_enumeration_type"):
            return [(0, die.attributes["DW_AT_byte_size"].value)]
        if die.tag == "DW_TAG_array_type":
            element = die.get_DIE_from_attribute("DW_AT_type")
            count = self.count(die)
            size, numbers = self.size(element), self.numbers(element, where)
            return [(index * size + offset, width) for index in range(count) for offset, width in numbers]
        if die.tag in ("DW_TAG_structure_type", "DW_TAG_union_type"):
            members = []
            for child in die.iter_children():
                if child.tag != "DW_TAG_member":
                    continue
                if "DW_AT_bit_size" in child.attributes:
                    raise SystemExit(f"{where}.{self.name(child)} is a bit field")
                base = child.attributes.get("DW_AT_data_member_location")
                numbers = self.numbers(child.get_DIE_from_attribute("DW_AT_type"), f"{where}.{self.name(child)}")
                members.append((self.name(child), [((base.value if base else 0) + offset, width)
                                                   for offset, width in numbers]))
            if die.tag == "DW_TAG_structure_type":
                return [number for _, numbers in members for number in numbers]
            if self.name(die) in UNIONS:
                return dict(members)[UNIONS[self.name(die)]]
            longest = max((numbers for _, numbers in members), key=len)
            for name, numbers in members:
                if not set(numbers) <= set(longest):
                    raise SystemExit(f"{where} is a union, and {name}'s numbers are not its other members'")
            return longest
        raise SystemExit(f"{where} is a {die.tag}, which means nothing to another machine")

    @staticmethod
    def count(die):
        """an array's elements"""
        count = 1
        for child in die.iter_children():
            if child.tag == "DW_TAG_subrange_type":
                bound = child.attributes.get("DW_AT_upper_bound")
                count *= bound.value + 1 if bound else child.attributes["DW_AT_count"].value
        return count

    def size(self, die):
        while "DW_AT_byte_size" not in die.attributes:
            if die.tag == "DW_TAG_array_type":
                return self.count(die) * self.size(die.get_DIE_from_attribute("DW_AT_type"))
            die = die.get_DIE_from_attribute("DW_AT_type")
        return die.attributes["DW_AT_byte_size"].value

    def layout(self, name, source):
        """its size, and its runs of numbers"""
        die = self.find(name, source)
        size = self.size(die)
        widths = [1] * size
        for offset, width in self.numbers(die, name):
            widths[offset:offset + width] = [width] + [0] * (width - 1)
        runs = []
        for width in widths:
            if not width:
                continue
            if runs and runs[-1][1] == width and runs[-1][0] < 255:
                runs[-1][0] += 1
            else:
                runs.append([1, width])
        return size, runs


def text(program):
    layouts = Layouts(program)
    lines = ["/*", "NET_LAYOUTS.H", "", "Written by port/macos9/tools/net_layouts.py: do not change it by hand.", "",
             "Where the numbers are in the netcode's messages (net_order.c): pairs of",
             "bytes, how many and how wide, ended by a zero.", "*/", ""]
    for name, source in STRUCTURES.items():
        size, runs = layouts.layout(name, source)
        lines.append(f"#define SIZE_{name} {size}")
        if all(width == 1 for _, width in runs):
            lines += ["/* (all bytes) */", ""]
            continue
        lines += [f"static unsigned char const layout_{name}[] =", "{"]
        row = "\t"
        for count, width in runs:
            pair = f"{count},{width}, "
            if len(row) + len(pair) > 100:
                lines.append(row.rstrip())
                row = "\t"
            row += pair
        lines += [row + "0", "};", ""]
    return "\n".join(lines)


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--check", action="store_true", help="compare it with the header instead of writing it")
    parser.add_argument("--program", type=Path, default=PROGRAM, help="the PC build, with its debugging information")
    args = parser.parse_args()
    made = text(args.program)
    if args.check:
        same = OUTPUT.exists() and OUTPUT.read_text() == made
        print("net_layouts.h is", "as the game has it" if same else "out of date")
        return 0 if same else 1
    OUTPUT.write_text(made)
    print(OUTPUT.relative_to(ROOT))
    return 0


if __name__ == "__main__":
    sys.exit(main())
