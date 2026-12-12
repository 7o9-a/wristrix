#!/bin/sh
# Walks through the watch app in the emulator and collects what it looks like: tour.sh emery OUT.png
set -eu
cd "$(dirname "$0")"
E=./emulator.sh; d=$(mktemp -d); n=10
shot() { n=$((n + 1)); $E shot "$d/$n.png"; }
$E start "$1" >/dev/null 2>&1; sleep 8; shot
$E demo link; sleep 5; shot
$E demo 'say?who=ben&room=ben&text=Are%20you%20still%20coming%20tonight%3F%20We%20start%20at%20eight%20%F0%9F%8D%95'; sleep 3; shot
$E pebble emu-button click up; sleep 1; shot
$E pebble emu-button click back; sleep 1; $E pebble emu-button click down; sleep 1; shot
$E pebble emu-button click select; sleep 0.2; shot
sleep 3; shot
$E demo 'say?who=clara&room=family&text=Ich%20kann%20Apfelkuchen%20mitbringen.%20Oma%20macht%20den%20mit%20Streuseln%2C%20und%20Ben%20wollte%20noch%20Sahne%20und%20Eis%20besorgen.%20Reicht%20das%20f%C3%BCr%20acht%20Leute%3F'; sleep 3; shot
$E pebble emu-button click down; sleep 1; shot
$E demo 'room?who=ben&room=ben'
./film.sh "$2" "$d"/*.png
rm -r "$d"
