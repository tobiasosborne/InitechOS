#!/bin/sh
set -eu
ref=dos/command/tests/dos33/reference/prompt-batch
img=build/prompt.img
truncate -s 368640 "$img"
mformat -i "$img" -f 360 ::
sh dos/command/tests/prompt-batch-media.sh "$ref" build "$img"
sed '/^tchain | more /d' "$ref/commands.txt" > build/commands
build/batch_fat "$img" --prompt build/commands > build/serial
tr -d '\r' < build/serial > build/text
sh dos/command/tests/prompt-batch-check.sh "$ref" build "$img" host
