/*
 * tinyboot.S - tiny UEFI x86_64 bootloader for tinysh
 *
 * Build (produces a PE32+ EFI application):
 *   make
 *
 * Secure Boot:
 *   - Disabled: copy BOOTX64.EFI to /EFI/BOOT/BOOTX64.EFI on the ESP.
 *   - Enabled:  sign BOOTX64.EFI with a key trusted by firmware (or enroll
 *               your own key / use shim+MOK), then copy it to the ESP.
 *   See boot/README.md for signing commands.
 */
    .intel_syntax noprefix
    .text
    .globl efi_main

/* Microsoft x64 ABI: rcx = ImageHandle, rdx = SystemTable */
efi_main:
    push    rbx
    sub     rsp, 0x20              /* shadow space */

    mov     [rip + ImageHandle], rcx
    mov     [rip + SystemTable], rdx

    /* ConOut = SystemTable->ConOut (offset 0x40) */
    mov     rbx, [rdx + 0x40]
    mov     [rip + ConOut], rbx

    /* ClearScreen(ConOut) */
    mov     rcx, rbx
    call    qword ptr [rbx + 0x30]

    /* Print messages */
    lea     rdx, [rip + msg_banner]
    call    print
    lea     rdx, [rip + msg_info]
    call    print
    lea     rdx, [rip + msg_sb]
    call    print
    lea     rdx, [rip + msg_key]
    call    print

    /* Wait for a key: ConIn->ReadKeyStroke */
    mov     rax, [rip + SystemTable]
    mov     rbx, [rax + 0x30]      /* ConIn */
1:
    mov     rcx, rbx
    lea     rdx, [rip + keybuf]
    call    qword ptr [rbx + 0x08] /* ReadKeyStroke */
    test    rax, rax               /* EFI_SUCCESS == 0 */
    jnz     1b

    xor     eax, eax               /* EFI_SUCCESS */
    add     rsp, 0x20
    pop     rbx
    ret

/* void print(CHAR16 *str) - rdx = string */
print:
    sub     rsp, 0x28
    mov     rcx, [rip + ConOut]
    /* rdx already points to string */
    mov     rax, [rcx + 0x08]      /* OutputString */
    call    rax
    add     rsp, 0x28
    ret

    .data
    .align 8
ImageHandle: .quad 0
SystemTable: .quad 0
ConOut:      .quad 0
keybuf:      .space 8              /* EFI_INPUT_KEY { UINT16 ScanCode; CHAR16 Char; } */

/* UCS-2LE strings */
    .align 2
msg_banner:
    .short 't','i','n','y','b','o','o','t',' ','-',' ','t','i','n','y','s','h',' ','U','E','F','I',' ','b','o','o','t','l','o','a','d','e','r',13,10,0
msg_info:
    .short 'B','u','i','l','d',':',' ','t','i','n','y',',',' ','n','o',' ','d','e','p','e','n','d','e','n','c','i','e','s',',',' ','P','E','3','2','+',' ','E','F','I',' ','a','p','p','.',13,10,0
msg_sb:
    .short 'S','e','c','u','r','e',' ','B','o','o','t',':',' ','O','K',' ','w','h','e','n',' ','s','i','g','n','e','d','/','t','r','u','s','t','e','d','.',' ','A','l','s','o',' ','b','o','o','t','s',' ','w','i','t','h',' ','S','e','c','u','r','e',' ','B','o','o','t',' ','o','f','f','.',13,10,0
msg_key:
    .short 'P','r','e','s','s',' ','a','n','y',' ','k','e','y',' ','t','o',' ','r','e','t','u','r','n',' ','t','o',' ','f','i','r','m','w','a','r','e','.','.',13,10,0
