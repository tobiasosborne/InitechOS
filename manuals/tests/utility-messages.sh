#!/bin/sh
# The message headings use the first display line of the uncatalogued strings.
set -eu
appendix=$1
while IFS='|' read -r program message; do
    if ! grep -Fq "\"$message" "../dos/$program/$program.c" ||
        ! grep -Fq "\\OtherMessage{$message" "$appendix"; then
        printf 'Missing or changed %s message: %s\n' "$program" "$message" >&2
        exit 1
    fi
done <<'MESSAGES'
diskutil|Format complete
diskutil|Format failure
diskutil|Insert new volume for drive
diskutil|Invalid Volume ID Format failure
diskutil|System transferred
diskutil|No room for system on destination disk
diskutil|Compare OK
diskutil|Compare error on disk
diskutil|Compare process ended
diskutil|FIRST volume bad or incompatible
diskutil|Target volume may be unusable
diskutil|Specified drive does not exist,
fdisk|Primary DOS partition already exists
fdisk|Cannot use FDISK on the system disk
MESSAGES
