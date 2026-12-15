# Build tinyboot (UEFI x86_64 PE32+ application)
# Requires: clang + lld-link (LLVM). No runtime deps.
#
# Usage:
#   make                 # build BOOTX64.EFI
#   make clean
#   make sign KEY=sb.key CRT=sb.crt
#   make gen-keys

CLANG   ?= clang
LLD     ?= lld-link
TARGET   = --target=x86_64-unknown-windows
CFLAGS   = $(TARGET) -ffreestanding -fno-stack-protector -fshort-wchar -mno-red-zone -Os -Wall -Wextra

EFI      = BOOTX64.EFI
OBJ      = boot.o

all: $(EFI)

boot.o: boot.S
	$(CLANG) $(CFLAGS) -c $< -o $@

$(EFI): $(OBJ)
	$(LLD) -subsystem:efi_application -entry:efi_main -filealign:512 -out:$@ $<

# Sign for UEFI Secure Boot (image must be trusted by DB/MOK/shim).
sign: $(EFI)
	@test -n "$(KEY)" && test -n "$(CRT)" || { echo "usage: make sign KEY=sb.key CRT=sb.crt"; exit 1; }
	sbsign --key "$(KEY)" --cert "$(CRT)" --output $(EFI).signed $(EFI)
	@echo "signed: $(EFI).signed"

# Generate a local Secure Boot key pair for enrollment (MOK/custom DB).
# Keep sb.key private.
gen-keys:
	openssl req -new -x509 -newkey rsa:2048 -sha256 -days 3650 -nodes \
		-subj "/CN=tinysh tinyboot Secure Boot/" \
		-keyout sb.key -out sb.crt
	openssl x509 -outform DER -in sb.crt -out sb.cer
	@echo "created: sb.key sb.crt sb.cer (enroll sb.cer via MOK/firmware setup)"

clean:
	rm -f $(OBJ) $(EFI) $(EFI).signed

.PHONY: all clean sign gen-keys
