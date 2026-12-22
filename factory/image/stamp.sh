# The release stamp of the shipped disks: every file, folder and volume
# label on C: and DATA reads 2-17-92 12:00p (initech-ipg18). One date for the
# whole release at noon is DOS 3.30's own practice (its files read 3-17-87
# 12:00p). 17 February 1992 is the date the InitechDOS books print for
# README.TXT; it precedes their March 1992 edition and the guest clock's
# first start, 1 March 1992 09:00 (start.sh), so nothing a user writes is
# ever older than the release. Sourced by the image scripts.
RELEASE_STAMP=698328000 # 1992-02-17 12:00:00 UTC
export SOURCE_DATE_EPOCH=$RELEASE_STAMP TZ=UTC LC_ALL=C MTOOLS_SKIP_CHECK=1
