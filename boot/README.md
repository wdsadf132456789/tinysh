# tinyboot

A tiny x86_64 UEFI bootloader/app for the `tinysh` project.

It is a **PE32+ EFI application** (not legacy BIOS MBR). It prints a small
banner, waits for a key, then returns to firmware.

## Why this works with Secure Boot

UEFI Secure Boot validates PE/COFF EFI images using signatures trusted by the
firmware.

- **Secure Boot off:** `BOOTX64.EFI` runs as-is.
- **Secure Boot on:** the same binary must be signed with a key the machine
  trusts (factory DB key, your own enrolled key, or loaded through `shim`/MOK).

The code itself is the same; the difference is the signature/trust.

## Build

Requires `clang` and `lld-link` (LLVM):

```sh
cd boot
make
```

This produces `BOOTX64.EFI`.

## Install to an EFI System Partition

```sh
# mount your ESP (example)
sudo mount /dev/sdX1 /boot/efi
sudo mkdir -p /boot/efi/EFI/BOOT
sudo cp BOOTX64.EFI /boot/efi/EFI/BOOT/BOOTX64.EFI
```

Or register it as a boot entry with `efibootmgr`.

## Secure Boot signing

Generate a local key (keep `sb.key` private):

```sh
make gen-keys
```

Sign the image:

```sh
make sign KEY=sb.key CRT=sb.crt
# use BOOTX64.EFI.signed
```

Then enroll `sb.cer` using firmware setup, `mokutil` (with shim), or your own
platform key workflow. `sbsign` is provided by the `sbsigntools` package.

## Notes

- This is intentionally minimal: it demonstrates a Secure-Boot-compatible UEFI
  entry point. It does **not** load a Linux kernel/initrd or `tinysh` yet.
- `tinysh` is a userspace shell; booting into it as an init replacement would
  require a Linux kernel/initramfs (or a separate freestanding kernel).
