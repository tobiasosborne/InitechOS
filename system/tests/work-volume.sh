# Sourced from the repository root. The installed C: partition starts at LBA 63.
boot=${SYSTEM_BOOT_IMAGE:-build/image/boot.img}
volume=${SYSTEM_WORK_IMAGE:-$boot@@32256}
