#!/bin/sh
# Project: Wyrm OS
# Date: 2026-11-25
# Authors: kwan, oda, sokpheng001
#
# Boot test: builds each kernel, boots it headless in QEMU and checks the serial
# console. QEMU never exits on its own, so each run is stopped as soon as its
# last expected line appears, or after BOOT_TIMEOUT seconds.
#
# A run is "<board>" or "<board>-<variant>":
#   el2    boot virt with virtualization on, so the kernel is entered at EL2
#   fault  self-test kernel (make KERNEL_TEST=fault): a deliberate exception must
#          be reported by the exception handler
#   abort  self-test kernel (make KERNEL_TEST=abort): a load from an unmapped address
#          must be reported as a data abort (translation fault) with FAR = the address
#   rodata self-test kernel: a write to a kernel constant must be a permission fault
#   nx     self-test kernel: a jump into kernel data must be an instruction abort
#          (permission fault): data is never executable
#   null   self-test kernel: a load from address 0 must be a translation fault
#   irq    self-test kernel (make KERNEL_TEST=irq): a software interrupt must go
#          through the interrupt controller, the IRQ vector and dispatch, and return;
#          an interrupt without a handler must be reported once and disabled
#   timer  self-test kernel (make KERNEL_TEST=timer): 50 timer ticks must arrive at
#          100 Hz, checked against the hardware counter
#   heap   self-test kernel (make KERNEL_TEST=heap): objects of every size class and
#          whole pages must not overlap, be reused after kfree, and bad frees refused
#   thread self-test kernel (make KERNEL_TEST=thread): three threads must take turns
#          in order, keep their registers across switches, and be freed on exit
#   sched  self-test kernel (make KERNEL_TEST=sched): three threads that never yield
#          must all get regular turns from the timer, then stop and be freed
#   user   self-test kernel (make KERNEL_TEST=user): programs run in user mode and use
#          system calls; bad pointers and unknown calls are refused; programs that
#          write their own code or read kernel memory are killed, the kernel lives on;
#          two copies of one program at the same addresses keep separate memory;
#          a program that gave up the console permission is refused printing;
#          a server answers two clients by message and a send to a program that
#          ends without receiving fails; a program seals and opens data with a key
#          from the kernel's key store, changed data, other handles and bad buffers
#          are refused, a destroyed key is dead, one program holds at most 8 keys,
#          and the keys a program still holds are wiped when it ends (rpi4: no keys
#          yet, the random generator is not strong)
#   pc     (board) x86_64 PC: OVMF firmware must start the Wyrm OS UEFI loader, which must
#          check the kernel's signature (KERNEL.SIG, SLH-DSA, made by the build),
#          load the kernel, leave the firmware and start it; the kernel must report the
#          memory map and screen it was handed, on COM1, after loading its own GDT and
#          IDT (pc-fault: an invalid opcode is reported with our GDT's selectors)
#          pc-pmm runs the pmm self-test below over the memory from UEFI; the allocator
#          must hold 900 MiB or more, and only pages the kernel can write
#   uefi, uefidt (virt only) UEFI firmware (edk2) must start the AArch64 loader
#          (make BOARD=virt uefi), which reports the UEFI version, 900-1024 MiB of free
#          memory and the firmware's ACPI tables (uefi) or, with ACPI off, its device
#          tree (uefidt), checks the kernel's signature and loads the kernel at its
#          addresses. uefi: with ACPI only, it must start the kernel without a device
#          tree; the kernel must take its RAM from the UEFI memory map, check and list
#          the ACPI tables (FACP, APIC, GTDT, SPCR among them), take its serial port
#          from the SPCR, its GICv2 from the MADT, its timer from the GTDT and its
#          virtio disk and keyboard from the DSDT, draw on the UEFI screen, start
#          HELLO.BIN from the disk and reach the shell. Both runs: the page allocator from the map as below, and the boot
#          messages on the 800x600 screen. uefidt: it must leave the firmware and start the
#          kernel at EL1 with that device tree (the same address in the kernel's DTB
#          line) and the UEFI memory map, which must boot as the normal virt run does,
#          up to the shell; the page allocator must take its RAM from that map (900 MiB
#          or more free) and keep memory for the firmware (more than 0 KiB)
#   uefigic3 (virt only) as uefi on a GICv3 machine: the GICv3 from the MADT
#   uefiboot (virt only) as uefipci with the disk image as the only disk: the loader
#          must find the GPT partition it was read from, and the kernel must read the
#          disk's GPT, mount that partition and start HELLO.BIN from it; a virtio
#          entropy device must seed the random generator (keys allowed)
#   uefihvf (virt only, Apple Silicon Macs) as uefiboot under Apple's hypervisor
#          (-accel hvf -cpu host, as UTM runs ARM virtual machines), on a GICv3 machine:
#          the hypervisor emulates the devices, so every device access must be one it
#          can decode, or QEMU stops. Skipped (not failed) on a host without the
#          hypervisor, such as the Linux CI runner
#   uefipci (virt only) as uefi with the disk and keyboard as virtio over PCI only:
#          both must be found and used through their firmware-assigned BARs above
#          512 GB (48-bit address space), and HELLO.BIN started from that disk
#   uefiimage (virt only) as uefi, booted from the GPT disk image (make BOARD=virt image)
#          as a plain disk instead of the ESP folder: edk2 must find the loader at the
#          removable-media path itself, and the image must stay unchanged
#   uefibad (virt only) the same with one bit of KERNEL.ELF changed: refused
#   gic3   (virt only) the normal boot on a GICv3 machine, entered at EL2
#   irqgic3 (virt only) the irq self-test below on a GICv3 machine
#   badsig, nosig, otherkey (pc only) the loader must refuse to start the kernel and
#          halt, before parsing it: one byte of KERNEL.ELF changed; KERNEL.SIG removed;
#          KERNEL.SIG made with a new key pair instead of the one the loader trusts
#   basecpu (pc only) the normal kernel on QEMU's basic CPU, with the hypervisor bit
#          cleared (no hypervisor may be named): the newer protections must
#          be reported unsupported (the other pc runs use -cpu max, where they are on)
#   fullhd (pc only) a 1920x1080 display: the console draws at scale 3, 106x36
#          characters, matching the host's rendering; the disks still work (the
#          screen's mapping must not reach other devices' registers)
#   pci    pc: the normal kernel with a device behind a PCI Express root port: the
#          scan must follow the bridge and find the device on its secondary bus.
#          virt: the normal kernel, started without firmware, with only PCI devices,
#          must find the configuration space in the device tree (QEMU's high ECAM,
#          above RAM), number the root port's bus, place every BAR in the device tree's
#          32-bit memory window, and use the disk behind the root port and the keyboard:
#          the test disk mounted and HELLO.BIN started from it
#   sata   (virt only) started without firmware, an AHCI controller with an empty CD
#          drive and the test disk: the CD skipped by its signature, the disk mounted
#   usbkbd pc: two USB keyboards, no PS/2 (see the case below). virt: started without
#          firmware, a USB keyboard and the test disk as a USB stick on an xHCI
#          controller: the stick mounted, and a typed line must come back exactly
#   nvme   pc: an NVMe SSD holding a copy of the boot image (see the case below).
#          virt: started without firmware, the test disk on an NVMe SSD as the only
#          disk: its BAR placed by the kernel, the disk mounted, HELLO.BIN started
#   image  (pc only) the normal kernel booted from the GPT disk image (make BOARD=pc
#          image) instead of the folder; the image must be unchanged afterwards
#   vhd    (pc only) the same from the fixed-size VHD made for VirtualBox
#          (wyrm-pc.vhd), read through QEMU's VHD driver; it must be unchanged too
#   guard  self-test kernel (pc only): a push into the unmapped page below the boot
#          stack must fault there and end in a double fault
#   ioapic self-test kernel (pc only): a device interrupt (the 8254 on ISA IRQ 0) must
#          reach its handler through the I/O APIC set up from the ACPI MADT, and stop
#          when masked; every pc run also checks the ACPI and I/O APIC report
#   irq, timer on pc: the same checks through the local APIC (a self-IPI, and its timer
#          against the time-stamp counter, both measured with the 8254)
#   rodata, nx, null on pc: the same checks against the kernel's own page tables, with
#          the address in CR2
#   stack  self-test kernel (pc only): an exception with a broken stack pointer must end
#          in a double fault reported from the double fault's own stack (TSS IST)
#   shell  the normal kernel (virt): commands typed at its shell through QMP must give
#          the right answers (version, ls, cat, run with an argument, echo, unknown)
#   desktop the normal kernel (virt, pc): the shell command desktop must move the
#          console into a window over the desktop; a screen dump must show the desktop,
#          the window's frame, buttons and title bar, and the console's background inside
#   appearance (pc only) desktop, then the appearance command switches to dark mode,
#          square corners, Wyrm Serif and the green accent: the shell reports them, a bad
#          value changes nothing, and the screen dump must show the dark look
#   daytime (pc only) the clock starts at 21:59 UTC; in the time zone +09:00 it is 06:59,
#          so the desktop following the time of day starts dark and must turn light by
#          itself at 07:00 (the shell is told, and the screen dump shows the light look)
#   settings (virt only) the disk (a copy) starts with a SETTINGS.TXT: the shell must
#          say it read it and use its look, time zone and dock (the dock once the
#          desktop is on); changes made with appearance, dock and timezone must be
#          written back, and the file read from the copy afterwards must hold them
#          exactly, with no SETTINGS.NEW left
#   badsettings (virt only) the copy's SETTINGS.TXT is damaged: it must be refused, the
#          defaults used, and the file left as it was
#   permission (pc only) a program without the windows permission asks for it: the
#          permission request takes the keys typed meanwhile, Allow once and Deny are
#          clicked, and the screen dump shows a third request still open
#   windows (pc only) desktop and about, then the tablet drags the About window and
#          clicks the console's: keys typed while About has the focus must not reach the
#          shell, and the screen dump must show the windows where they were moved
#   fonts  the normal kernel (virt, pc): SANS.TTF added through the font reader and its
#          sample drawn on the desktop exactly as the host draws it
#   photo  (pc only) wallpaper PHOTO.PNG: refused before the desktop, for a missing file
#          and for a file that is not a PNG; then read and scaled by PNGRD.BIN (no
#          permissions), given back with wallpaper default, read again and kept when
#          the look turns dark: the screen dump shows the photo's four quarters
#   scene  (pc only) the dark desktop's living wallpaper: of three twinkling stars no
#          window covers, at least one must differ from the still wallpaper (each is
#          unseen for one frame of its cycle, never two at once), and pixels just outside
#          their squares must be the still wallpaper
#   aurora (pc only) wallpaper aurora, then the dark look with motion off: the screen
#          dump must show the northern lights' night (curtains, sky and mountains) right
#          of the console's window exactly as the host draws it
#   sea    (pc only) wallpaper sea, then the light look with motion off: the screen
#          dump must show the slow sea by day (sky, sun, horizon, water and the sun's
#          path of light) right of the console's window exactly as the host draws it
#   city   (pc only) wallpaper city, then the dark look with motion off: the screen
#          dump must show the night city (sky, far and near towers, lit and dark
#          windows) right of the console's window exactly as the host draws it
#   clouds (pc only) the light desktop's living wallpaper: on the clouds' rows right of
#          the console's window, some point must differ from the still sky (the host test
#          checks that this holds at every frame), and the sky above the clouds' band
#          and the hills below it must be the still wallpaper
#   still  (pc only) the same with "appearance motion off" (Reduce motion) after the stars
#          have moved: the three stars must be the still wallpaper again, and stay so
#   stillday (pc only) the same by day: after the clouds have moved, motion off must leave
#          every point of the clouds run as the still sky
#   appwin the normal kernel (virt, pc): on the desktop, WINDOW.BIN without -w must be
#          refused the windows permission; with -w it opens a window and draws in it,
#          the kernel closes the window when the program ends, and the screen dump
#          shows a program's window, its drawing, its text and its picture
#   appinput (pc only) a program's window with the tablet and keyboard: keys typed while it
#          has the focus and clicks in it reach only that program, its close button is
#          reported to it, and once it ends the shell gets the keyboard back
#   nodhcp virt only: the normal kernel with a network card and no DHCP server
#   smalldesk  pc only: an 800x600 screen; the desktop's console window leaves room
#          for the wallpaper
#   netshell  the normal kernel with a network card: the shell's ip and ping commands
#   net    self-test kernel (make KERNEL_TEST=net) with a virtio network card (MMIO on
#          virt, PCI on pc): DHCP, ARP, ping, DNS (tests/dns_server.py) and a TCP echo
#          (tests/tcp_echo_server.py) with a refused port, and the network system calls
#          from a program (NETTEST.BIN)
#   usbnet pc only: the same self-test with QEMU's USB Ethernet adapter (usb-net, CDC
#          ECM) on an xHCI controller as the only card: found in its ECM configuration
#          with the address from its MAC string; every frame goes over bulk transfers
#   e1000, e1000-82545em, e1000e  pc only: the same self-test with QEMU's Intel
#          e1000 (82540EM), e1000-82545em (VMware's e1000) or e1000e (82574L) card
#          on QEMU's user network: the card is found (address, link up), an ARP request
#          goes out and the gateway's reply comes back; wrong frame sizes are refused
#   keyboard self-test kernel (make KERNEL_TEST=keyboard; virt, and pc with the PS/2
#          keyboard through the I/O APIC): once it is
#          ready, a line typed through QMP (tests/send_keys.py) must come back exactly
#   disk   self-test kernel (make KERNEL_TEST=disk): the test disk's
#          signature must be read, sectors written at its end read back the same,
#          and out-of-range requests refused
#   pmm    self-test kernel (make KERNEL_TEST=pmm): every free page must be handed out
#          once, written, and returned; double and misaligned frees are refused
#   smash  self-test kernel (make KERNEL_TEST=smash): a buffer overflow on the stack
#          must be caught by the stack canary, and the system halted
#   heapsmash self-test kernel (make KERNEL_TEST=heapsmash): a heap buffer overflow
#          into a freed neighbour must be caught when that block is handed out next
#   kstack self-test kernel (make KERNEL_TEST=kstack): a thread that runs past the end
#          of its stack must be caught when it is switched away from, and the system
#          halted
#
# The normal kernels (virt, virt-el2, rpi4, pc) show their boot messages on the screen
# (QEMU's ramfb on virt, the firmware framebuffer on the Pi, the UEFI GOP framebuffer on
# the PC); a screen dump taken through
# QMP (tests/screen_check.py) must match the host's rendering of the first lines.

set -u

QEMU=${QEMU:-qemu-system-aarch64}
BOOT_TIMEOUT=${BOOT_TIMEOUT:-10}
# after_missing: the after_lines (one per line) that do not appear, in their order, after
# the first line of the log holding after_mark; prints nothing when all are there.
after_missing() {
    rest=$(tr -d '\r' < "$log" | awk -v m="$after_mark" 'f; index($0, m) { f = 1 }')
    printf '%s\n' "$after_lines" | while IFS= read -r line; do
        if printf '%s\n' "$rest" | grep -qF -- "$line"; then
            rest=$(printf '%s\n' "$rest" | awk -v m="$line" 'f; index($0, m) { f = 1 }')
        else
            echo "$line (after \"$after_mark\")"
        fi
    done
}

RUNS=${RUNS:-"virt virt-el2 rpi4 virt-fault rpi4-fault virt-abort rpi4-abort virt-irq rpi4-irq virt-timer rpi4-timer virt-pmm rpi4-pmm virt-rodata rpi4-rodata virt-nx rpi4-nx virt-null rpi4-null virt-heap rpi4-heap virt-thread rpi4-thread virt-sched rpi4-sched virt-user rpi4-user virt-disk rpi4-disk virt-keyboard virt-keyburst virt-net virt-nodhcp virt-netshell virt-shell virt-settings virt-badsettings virt-desktop virt-appwin virt-fonts virt-pci virt-nvme virt-usbkbd virt-usbtablet virt-sata virt-vconsole virt-xhciacpi pc pc-basecpu pc-fullhd pc-smalldesk pc-pci pc-fault pc-stack pc-pmm pc-rodata pc-nx pc-null pc-guard pc-irq pc-timer pc-ioapic pc-keyboard pc-disk pc-user pc-shell pc-desktop pc-appearance pc-daytime pc-windows pc-appwin pc-permission pc-photo pc-aurora pc-sea pc-city pc-scene pc-clouds pc-still pc-stillday pc-fonts pc-appinput pc-terminal pc-dock pc-dockset pc-poweroff pc-reboot pc-nvme pc-usb pc-usbkbd pc-usbmouse pc-usbtablet pc-usbstick pc-usbboot pc-virtio pc-virtkbd pc-net pc-netshell pc-usbnet pc-e1000 pc-e1000-82545em pc-e1000e pc-image pc-vhd pc-badsig pc-nosig pc-otherkey virt-uefi virt-uefiimage virt-uefidt virt-uefibad virt-uefigic3 virt-uefipci virt-uefiboot virt-uefihvf virt-uefisata virt-gic3 virt-irqgic3 virt-smash rpi4-smash pc-smash virt-heapsmash rpi4-heapsmash pc-heapsmash virt-kstack rpi4-kstack pc-kstack"}
LOG_DIR=build/test
MAKE=${MAKE:-make}
QEMU_X86=${QEMU_X86:-qemu-system-x86_64}
# x86 PCs are emulated (not virtualized) and boot through UEFI firmware: allow longer.
PC_BOOT_TIMEOUT=${PC_BOOT_TIMEOUT:-40}
# UEFI firmware for the pc runs (the same search as board/pc/pc.mk).
OVMF=${OVMF:-$(for f in /opt/homebrew/share/qemu/edk2-x86_64-code.fd \
    /usr/local/share/qemu/edk2-x86_64-code.fd /usr/share/qemu/edk2-x86_64-code.fd \
    /usr/share/ovmf/OVMF.fd /usr/share/OVMF/OVMF.fd; do [ -f "$f" ] && echo "$f" && break; done)}
# pc-image: firmware code with its own variable store (a pair from one build), as a real
# PC has. Without one, OVMF keeps its variables in an NvVars file it writes to the EFI
# system partition, which would change the image under test.
OVMF_PAIR=$(for d in /opt/homebrew/share/qemu/edk2-x86_64-code.fd:/opt/homebrew/share/qemu/edk2-i386-vars.fd \
    /usr/local/share/qemu/edk2-x86_64-code.fd:/usr/local/share/qemu/edk2-i386-vars.fd \
    /usr/share/OVMF/OVMF_CODE_4M.fd:/usr/share/OVMF/OVMF_VARS_4M.fd; do
    [ -f "${d%%:*}" ] && [ -f "${d#*:}" ] && echo "$d" && break; done)
PYTHON=${PYTHON:-python3}
# pc: QEMU without KVM names itself through the hypervisor CPUID leaf.
PC_VM_LINE='VM:     QEMU (TCG emulation) (signature "TCGTCGTCGTCG")'
# PCI Express devices for virt-pci and virt-uefi: a root port with a virtio RNG behind
# it, and a second virtio RNG on bus 0.
VIRT_PCI_DEVICES="-device pcie-root-port,id=rp1,chassis=1,bus=pcie.0,addr=0x2
              -device virtio-rng-pci,bus=rp1 -device virtio-rng-pci,bus=pcie.0,addr=0x3"

# UEFI firmware for 64-bit ARM (virt-uefi runs), as the Makefile's UEFI_FW_AA64.
UEFI_FW_AA64=${UEFI_FW_AA64:-$(for f in /opt/homebrew/share/qemu/edk2-aarch64-code.fd \
    /usr/local/share/qemu/edk2-aarch64-code.fd /usr/share/qemu/edk2-aarch64-code.fd \
    /usr/share/AAVMF/AAVMF_CODE.fd; do [ -f "$f" ] && echo "$f" && break; done)}

# What the keyboard run types: capitals and shifted symbols exercise Shift.
KEYS_TEXT='Hello, Wyrm OS! a+b=(c) "ok"? [x]_y'

# The shell's prompt (include/shell.h), and the commands the shell run types ("\b" is
# Backspace: "echo Hi theX\bre" must print "Hi there").
SHELL_PROMPT="wyrm> "
SHELL_INPUT='version\nls\ncat HELLO.TXT\ncat CONTROL.TXT\nrun HELLO.BIN 41\nrun CHELLO.BIN 7\nfont SANS.TTF A\nfont HELLO.TXT\necho Hi theX\bre\nbogus\nclear\necho screen  cleared\n'
# What "font SANS.TTF A" must report, read from the same file by fontTools (Wyrm Sans has
# no control points, so its point counts are the reader's too).
sans_facts() {
    python3 -I - "$1" <<'PY'
import sys
from fontTools.ttLib import TTFont
f = TTFont(sys.argv[1])
hh, glyf, name = f["hhea"], f["glyf"], f.getBestCmap()[0x41]
coords, ends, _ = glyf[name].getCoordinates(glyf)
print("SANS.TTF: %d units per em, ascent %d, descent %d" % (f["head"].unitsPerEm,
      hh.ascent, hh.descent))
print("A: advance %d, %d contours, %d points" % (f["hmtx"][name][0], len(ends), len(coords)))
PY
}

# Screen mode of both boards (board/*/board.h), the console's character cell height and
# background color (include/fbcon.h), and the banner the kernel prints first.
SCREEN_W=1024
SCREEN_H=768
CELL_H=20
CELL_W=12 # FBCON_CELL_W(2): these screens all use the console scale 2
CONSOLE_BG=000030
BANNER="$(sed -n 's/^#define WYRM_NAME *"\(.*\)"/\1/p' include/version.h) $(sed -n \
    's/^#define WYRM_VERSION *"\(.*\)"/\1/p' include/version.h)"

mkdir -p "$LOG_DIR"
# The host tool that puts files on and reads them from test disk images.
sh tests/fatfile.sh > "$LOG_DIR/fatfile.log" 2>&1
status=0

# The desktop's wallpaper, worked out on the host by the same library code
# (tests/wallpaper_test.c): wall W H light|dark X Y prints the colour of that pixel.
if ! sh tests/wallpaper_test.sh > "$LOG_DIR/wallpaper-build.log" 2>&1; then
    echo "  FAIL    boot: cannot build the wallpaper reference (see $LOG_DIR/wallpaper-build.log)"
    exit 1
fi
wall() {
    build/host/wallpaper_test --pixel "$@"
}
# glass W H light|dark X Y fill|edge: a pixel of a window's glass frame or title bar.
glass() {
    build/host/wallpaper_test --glass "$@"
}
# icon ICON SIZE X Y BG: a pixel of an icon over colour BG (tests/icons_test.c).
if ! sh tests/icons_test.sh > "$LOG_DIR/icons-build.log" 2>&1; then
    echo "  FAIL    boot: cannot build the icons reference (see $LOG_DIR/icons-build.log)"
    exit 1
fi
icon() {
    build/host/icons_test --pixel "$@"
}

# The reference screens are drawn on the host by the same console code (fbcon_test).
if ! sh tests/fbcon_test.sh > "$LOG_DIR/fbcon-build.log" 2>&1; then
    echo "  FAIL    boot: cannot build the screen reference (see $LOG_DIR/fbcon-build.log)"
    exit 1
fi

board_name() {
    case "$1" in
    virt) echo "qemu-virt" ;;
    rpi4) echo "raspberry-pi-4" ;;
    pc) echo "pc (x86_64, UEFI)" ;;
    esac
}

# RAM the kernel must find in the Device Tree. virt: QEMU's own DTB (-m 1G).
# rpi4: QEMU fills the memory node with the RAM below the VideoCore split.
board_ram() {
    case "$1" in
    virt) echo "RAM:    1024 MiB in 1 region" ;;
    rpi4) echo "RAM:    960 MiB in 1 region" ;;
    esac
}

# Pages the allocator tracks: all of the RAM above, in 4 KB pages.
board_pages() {
    case "$1" in
    virt) echo "free of 262144 (4 KB each)" ;;
    rpi4) echo "free of 245760 (4 KB each)" ;;
    esac
}

# Lines every kernel must print; the kernel must always end up at EL1. Both boards
# also boot with the 64 MiB FAT32 test disk from the Makefile and must find it.
common_expect() {
    # pc: OVMF starts our UEFI loader, which loads the kernel at 2 MiB, leaves the
    # firmware and starts it; the kernel reports what it was handed. (OVMF's vendor string
    # varies: "EDK II" from Homebrew, "Debian distribution of EDK II".)
    if [ "$1" = pc ]; then
        printf '%s\n' "$(sed -n 's/^#define WYRM_NAME *"\(.*\)"/\1/p' include/version.h) UEFI loader" \
            "UEFI:   2." ", firmware " "EDK II" \
            "Loader: kernel signature OK (SLH-DSA-SHAKE-256s, key " \
            'Loader: kernel \WYRM\KERNEL.ELF, ' \
            ", entry 0x0000000000200000" "Loader: left UEFI, starting the kernel" "$BANNER" \
            "Board:  pc (x86_64, UEFI)" "CPU:    own GDT, TSS and IDT loaded" \
            "$PC_VM_LINE" \
            "Kernel: 0x0000000000200000 - " " MiB usable in " \
            "Screen: " " pixels at 0x" "(from UEFI)" "Pages:  " "kept for now: " \
            "MMU:    own 4-level page tables" " firmware pages released; " \
            "APIC:   local APIC " "legacy PIC masked" "Loader: ACPI root pointer at 0x" \
            "ACPI:   revision 2, OEM BOCHS" "IOAPIC: 0 at 0x00000000fec00000, GSI 0" \
            "GSI 0 and up; 24 device interrupts, all masked" "ISA IRQ 0 -> GSI 2" \
            "Console: 106x40 characters on the screen" "Timer:  100 Hz tick, APIC timer " \
            "Keys:   PS/2 keyboard (i8042) on ISA IRQ 1, vector 49" \
            " devices, configuration space at 0x00000000e0000000, buses 0-255" \
            "PCI:    00:1f.2 8086:2922 SATA (AHCI), driver ahci" \
            "PCI:    00:00.0 8086:29c0 host bridge, needs no driver" \
            "PCI:    00:1f.3 8086:2930 SMBus, no driver" " devices without a working driver" \
            "Disk:   ahci1: \"QEMU HARDDISK\", 64 MiB, read-only" \
            "FS:     FAT32 volume \"WYRMOS TEST\" on ahci1" \
            "Hello from Wyrm OS on x86_64!"
        return
    fi
    printf '%s\n' "Board:  $(board_name "$1")" "EL:     1" "$(board_ram "$1")" \
        "$(board_pages "$1")" "MMU:    on, caches on" "Hello from Wyrm OS!" \
        "Timer:  100 Hz tick" " ms, ticking"
    case "$1" in
    virt) printf '%s\n' "Disk:   virtio block device at 0x" "131072 sectors (65536 KiB)" \
        "virtio: 32 slots, 2 in use" "Keys:   QEMU Virtio Keyboard at 0x" 'FS:     FAT32 volume "WYRMOS TEST" on vda' \
        "Screen: 1024x768 ramfb, 32-bit pixels at 0x" "Console: 85x38 characters on the screen" ;;
    rpi4) printf '%s\n' "Disk:   SD card (SDSC) at 0x" "131072 sectors (65536 KiB)" \
        'FS:     FAT32 volume "WYRMOS TEST" on sd0' \
        "Screen: 1024x768 firmware framebuffer, 32-bit pixels at 0x" \
        "Console: 85x38 characters on the screen" ;;
    esac
}

# "NAME SIZE bytes adler32 SUM" for a file in tests/disk/, as the FAT32 self-test prints
# it after reading the file from the disk: Adler-32 from RFC 1950, section 8.2.
# The shell's ls line for a file on the test disk: its size, right-aligned in 8 columns.
ls_line() {
    printf '%8d  %s' "$(wc -c < "tests/disk/$1")" "$1"
}

disk_file() {
    sum=$(od -An -v -tu1 "tests/disk/$1" |
        awk 'BEGIN { a = 1; b = 0 }
             { for (i = 1; i <= NF; i++) { a = (a + $i) % 65521; b = (b + a) % 65521 } }
             END { printf "%x", b * 65536 + a }')
    echo "$1 $(wc -c < "tests/disk/$1" | tr -d ' ') bytes adler32 $sum"
}

# Name of the board's disk, as the kernel registers it.
board_disk() {
    case "$1" in
    virt) echo vda ;;
    rpi4) echo sd0 ;;
    esac
}

# What user/<arch>/hello.S prints when it runs.
HELLO_BIN_LINE="Hello from HELLO.BIN, loaded from disk!"

# A normal kernel (no self-test) starts HELLO.BIN from the disk once it is up.
# ...waits for it to end, then starts the shell.
# (pc: from the test disk, ahci1.)
first_program_expect() {
    # The whole line: the kernel prints it before the program can run, so the program's
    # output must not land inside it.
    disk=$(board_disk "$1")
    [ "$1" = pc ] && disk=ahci1
    printf '%s\n' "Exec:   starting HELLO.BIN from $disk" "$HELLO_BIN_LINE"
    printf '%s\n' "Shell:  type help for the commands" "$SHELL_PROMPT"
}

# The random number generator's seed on each board in QEMU: virt's Device Tree has a
# 256-bit /chosen/rng-seed; the Cortex-A72 (both ARM boards) has no RNDR, and the raspi4b
# machine passes no seed; -cpu max has RDSEED. Without a strong source keys are refused.
random_expect() {
    case "$1" in
    virt) echo "Random: 256 bits from DT rng-seed, keys allowed" ;;
    pc) echo "Random: 256 bits from RDSEED, keys allowed" ;;
    *) echo "Random: no strong source, keys refused" ;;
    esac
}

# The console shows the boot messages: its first three lines (an empty one, the banner,
# the board) must match the host's rendering pixel for pixel, and the strip below the
# last whole line must have the background color. When the boot report is longer than
# the screen (the pc), it has scrolled: the three lines that should now be at the top
# are taken from the serial log, which gets the same text. Sets screen_bad.
check_screen() {
    if [ -n "$screen_lines" ]; then
        # the run says what the top rows show: compare just those
        sw=$SCREEN_W sh_=$SCREEN_H
        [ "$board" = pc ] && sw=1280 sh_=800
        ref="$LOG_DIR/screen-ref-$run.ppm"
        top1=${screen_lines%%|*} top2=${screen_lines#*|}
        if build/host/fbcon_test render "$ref" $sw $sh_ "$top1" "$top2"; then
            screen_bad=$($PYTHON tests/screen_check.py "$qmp" "$LOG_DIR/screen-$run.ppm" \
                $sw $sh_ --ref "$ref" 0 $((2 * CELL_H)) \
                "$((sw - 1)),$((sh_ - 1))=$CONSOLE_BG" 2>&1) ||
                screen_bad=${screen_bad:-"screen check failed"}
        else
            screen_bad="cannot render the reference screen"
        fi
    elif [ -n "$screen_pixels" ]; then
        # the run says which pixels must have which color (the mouse pointer's arrow)
        sw=$SCREEN_W sh_=$SCREEN_H
        [ "$board" = pc ] && sw=1280 sh_=800
        # shellcheck disable=SC2086 # screen_pixels holds several pixels on purpose
        screen_bad=$($PYTHON tests/screen_check.py "$qmp" "$LOG_DIR/screen-$run.ppm" \
            $sw $sh_ $screen_pixels 2>&1) || screen_bad=${screen_bad:-"screen check failed"}
    elif [ -z "$variant" ] || [ "$variant" = el2 ] || [ "$run" = virt-uefidt ] ||
        [ "$run" = virt-uefi ] || [ "$run" = pc-fullhd ]; then
        ref="$LOG_DIR/screen-ref-$run.ppm"
        # pc: the screen mode OVMF picks in QEMU (1280x800); virt-uefidt: the one edk2
        # gives its ramfb screen (800x600), which the kernel keeps; the others: board.h.
        sw=$SCREEN_W sh_=$SCREEN_H
        [ "$board" = pc ] && sw=1280 sh_=800
        [ "$board" = virt ] && [ -n "$uefi_aa64" ] && sw=800 sh_=600
        # pc-fullhd: a 1920x1080 display, where the console draws at scale 3
        cw=$CELL_W ch=$CELL_H
        [ "$run" = pc-fullhd ] && sw=1920 sh_=1080 cw=18 ch=30
        top1="" top2="$BANNER" top3="Board:  $(board_name "$board")"
        # the screen rows the kernel has used: its lines from the empty one before the
        # banner (a line longer than the screen is wide takes several rows), the last
        # one the row the cursor is on
        kernel_text=$(tr -d '\r' < "$log" | awk -v b="$BANNER" -v cols=$((sw / cw)) \
            '$0 == b && !f { f = 1; print "" }
             f { if ($0 == "") print ""
                 for (i = 1; i <= length($0); i += cols) print substr($0, i, cols) }')
        rows=$(($(printf '%s\n' "$kernel_text" | wc -l) + 0))
        scrolled=$((rows - sh_ / ch))
        if [ "$scrolled" -gt 0 ]; then
            top1=$(printf '%s\n' "$kernel_text" | sed -n "$((scrolled + 1))p")
            top2=$(printf '%s\n' "$kernel_text" | sed -n "$((scrolled + 2))p")
            top3=$(printf '%s\n' "$kernel_text" | sed -n "$((scrolled + 3))p")
        fi
        if build/host/fbcon_test render "$ref" $sw $sh_ "$top1" "$top2" "$top3"; then
            screen_bad=$($PYTHON tests/screen_check.py "$qmp" "$LOG_DIR/screen-$run.ppm" \
                $sw $sh_ --ref "$ref" 0 $((3 * ch)) \
                "$((sw - 1)),$((sh_ - 1))=$CONSOLE_BG" 2>&1) ||
                screen_bad=${screen_bad:-"screen check failed"}
        else
            screen_bad="cannot render the reference screen"
        fi
    fi
}

for run in $RUNS; do
    board=${run%%-*}
    variant=
    case "$run" in *-*) variant=${run#*-} ;; esac

    make_args="BOARD=$board"
    qemu_cmd=$QEMU
    rtc_base=
    timeout=$BOOT_TIMEOUT
    [ "$board" = pc ] && timeout=$PC_BOOT_TIMEOUT
    type_when=
    type_text=
    screen_lines=
    screen_pixels=
    screen_settle=
    type_device=
    pointer_steps=
    must_exit=
    forbid=
    after_mark=
    after_lines=
    screen_bad=
    boots=
    refused=
    pc_cpu=max
    build_dir="build/$board"
    machine_opts=
    pc_extra=
    virt_extra=
    dns_port= # the network runs: tests/dns_server.py on 127.0.0.1 at this UDP port
    tcp_port= # ...and tests/tcp_echo_server.py at this TCP port (the next one stays closed)
    virt_pci_only=
    virt_pci_net= # virt-uefipci: a network card over PCI as well
    virt_pci_direct=
    pc_boot= # default: the ESP folder of the variant's own build (set below)
    pc_boot_fmt=raw
    pc_firmware="-drive if=pflash,format=raw,readonly=on,file=$OVMF"
    uefi_aa64=
    uefi_esp="build/virt/uefi/esp"
    uefi_drive= # default: the ESP folder (set below)
    virt_cpu="-cpu cortex-a72"
    virt_image_only=
    virt_sata= # virt-uefisata: the disk image on SATA
    vcon_expect= # lines the virtio console's output must hold (virt-vconsole)
    virt_disk= # virt-settings, virt-badsettings: a copy of the test disk
    settings_after= # the SETTINGS.TXT the copy must hold after the run
    expect=$(common_expect "$board")
    case "$variant" in
    "")
        if [ "$board" = pc ]; then
            expect=$(printf '%s\n' "$expect" "NX on, SMEP on, SMAP on, UMIP on")
        fi
        expect=$(printf '%s\n' "$expect" "$(random_expect "$board")" \
            "$(first_program_expect "$board")")
        ;;
    pci)
        if [ "$board" = virt ]; then
            # Only PCI devices, and no firmware: the kernel must number the root
            # port's bus and place every BAR itself, then use the disk behind the port.
            # The test disk behind a root port, a keyboard and a transitional virtio
            # RNG on bus 0, and a modern virtio network card on QEMU's user network (as
            # UTM gives it), which must get an address from DHCP.
            virt_pci_direct="-device pcie-root-port,id=rp1,chassis=1,bus=pcie.0,addr=0x2
              -device virtio-blk-pci,drive=disk0,bus=rp1,disable-legacy=on
              -device virtio-keyboard-pci,addr=0x3 -device virtio-rng-pci,addr=0x4
              -netdev user,id=n0 -device virtio-net-pci,netdev=n0,addr=0x5,disable-legacy=on"
            timeout=$((timeout + 10)) # DHCP at boot
            expect=$(printf '%s\n' "$expect" | grep -vF -e "virtio: 32 slots" \
                -e "Keys:   QEMU" -e "Disk:   virtio block device at 0x")
            expect=$(printf '%s\n' "$expect" "virtio: 32 slots, 0 in use" \
                "PCI:    set up without firmware: 1 bridge bus, memory window 0x0000000010000000, 751 MiB" \
                "PCI:    6 devices, configuration space at 0x0000004010000000, buses 0-255" \
                "PCI:    2 memory windows: 0x0000000010000000 751 MiB 0x0000008000000000 524288 MiB" \
                'Keys:   virtio keyboard "QEMU Virtio Keyboard" at 00:03.0, polled' \
                "Disk:   virtio block device at 01:00.0, 131072 sectors (65536 KiB)" \
                "PCI:    00:00.0 1b36:0008 host bridge, needs no driver" \
                "PCI:    00:02.0 1b36:000c PCI bridge, needs no driver" \
                "PCI:    00:03.0 1af4:1052 other, driver virtio-input" \
                "Random: 256 bits from virtio-rng at 00:04.0, keys allowed" \
                "PCI:    00:04.0 1af4:1005 other, driver virtio-rng" \
                "PCI:    01:00.0 1af4:1042 storage, driver virtio-blk" \
                "Net:    virtio-net at 00:05.0, address 52:54:00:12:34:56, link up" \
                "PCI:    00:05.0 1af4:1041 network, driver virtio-net" \
                "Net:    address 10.0.2.15/24 from DHCP server 10.0.2.2, lease 86400 s" \
                'FS:     FAT32 volume "WYRMOS TEST" on vda' \
                "$(first_program_expect virt)") # last: the run waits for it
            forbid="(MCFG)"
        else
        # pc: a device behind a PCI Express root port (a bridge) must be found on the
        # bridge's secondary bus.
        pc_extra="-device pcie-root-port,id=rp1,chassis=1,bus=pcie.0,addr=0x2
              -device virtio-rng-pci,bus=rp1"
        expect=$(printf '%s\n' "$expect" "PCI:    00:02.0 1b36:000c PCI bridge, needs no driver" \
            "PCI:    01:00.0 1af4:1044 other, no driver" "PCI:    7 devices," \
            "PCI:    3 of 7 devices without a working driver" "$(first_program_expect pc)")
        fi
        ;;
    usb)
        # pc only: an xHCI USB controller (QEMU's qemu-xhci) with a keyboard, a tablet and
        # a USB 1.1 keyboard (full speed) must be taken over, reset and started; every
        # device must be addressed and its device descriptor read.
        pc_extra="-device qemu-xhci,id=xhci -device usb-kbd,bus=xhci.0
              -device usb-tablet,bus=xhci.0 -device usb-kbd,bus=xhci.0,usb_version=1"
        expect=$(printf '%s\n' "$expect" "1b36:000d USB, driver xhci" "USB:    xHCI 1." \
            ", 8 ports, 64 slots; 3 of 3 devices set up" \
            "USB:    port 5, high speed: 0627:0001, USB 2.00, class 00/00/00, keyboard" \
            "USB:    port 6, high speed: 0627:0001, USB 2.00, class 00/00/00" \
            "USB:    port 7, full speed: 0627:0001, USB 2.00, class 00/00/00, keyboard" \
            "$(first_program_expect pc)")
        ;;
    usbstick)
        # pc only: two USB sticks (QEMU's usb-storage), one holding a copy of the test disk
        # and one a copy of the boot disk image (make BOARD=pc image), as when the PC
        # boots from a stick, must be set up over Bulk-Only Transport, identified with SCSI
        # commands (a disk, its model and size) and read: the test disk's FAT32 volume
        # mounted as usb0, the boot stick's GPT checked and its partition mounted, and the
        # disk self-test's reads (multi-block reads equal to single-block ones, bad
        # requests and writes refused) passed on both. The copies must stay unchanged; as
        # in the nvme run, OVMF gets its own variable store.
        make_args="$make_args KERNEL_TEST=disk all image"
        build_dir="build/$board-test-disk"
        stick_img="$LOG_DIR/stick-$run.img"
        stick2_img="$LOG_DIR/stick2-$run.img"
        if [ -z "$OVMF_PAIR" ]; then
            echo "  FAIL    boot $run: no UEFI firmware with a separate variable store found"
            status=1
            continue
        fi
        mkdir -p "$LOG_DIR"
        cp "${OVMF_PAIR#*:}" "$LOG_DIR/vars-$run.fd"
        pc_firmware="-drive if=pflash,format=raw,readonly=on,file=${OVMF_PAIR%%:*}
              -drive if=pflash,format=raw,file=$LOG_DIR/vars-$run.fd"
        pc_extra="-device qemu-xhci,id=xhci
              -drive if=none,id=stick,format=raw,file=$stick_img
              -device usb-storage,bus=xhci.0,drive=stick,removable=on
              -drive if=none,id=stick2,format=raw,file=$stick2_img
              -device usb-storage,bus=xhci.0,drive=stick2,removable=on"
        expect=$(printf '%s\n' "$expect" "USB:    xHCI 1." \
            ", 8 ports, 64 slots; 2 of 2 devices set up" \
            ", class 00/00/00, storage" \
            "\"QEMU QEMU HARDDISK\", 64 MiB in 512-byte blocks, removable, read-only" \
            "FS:     FAT32 volume \"WYRMOS TEST\" on usb0" \
            "Part:   usb1: GPT with 1 partition" \
            "FS:     FAT32 volume \"WYRM OS\" on usb1p1" \
            "Self-test: USB usb0 reads OK, bad requests and writes refused" \
            "Self-test: USB usb1 reads OK, bad requests and writes refused" \
            "Self-test: AHCI disk OK")
        ;;
    usbboot)
        # pc only: the normal kernel booted by OVMF from a USB stick holding a copy of the
        # boot disk image, as on a real PC. The test disk's volume is mounted first, and an
        # NVMe SSD holds another copy whose partition has a different GUID (as a PC's own
        # EFI system partition), mounted before the stick: the kernel must pick the stick's
        # partition by the GUID the loader passed, and start HELLO.BIN and the shell from
        # it. The copies must stay unchanged.
        make_args="$make_args all image"
        stick_img="$LOG_DIR/stick-$run.img"
        if [ -z "$OVMF_PAIR" ]; then
            echo "  FAIL    boot $run: no UEFI firmware with a separate variable store found"
            status=1
            continue
        fi
        mkdir -p "$LOG_DIR"
        cp "${OVMF_PAIR#*:}" "$LOG_DIR/vars-$run.fd"
        pc_firmware="-drive if=pflash,format=raw,readonly=on,file=${OVMF_PAIR%%:*}
              -drive if=pflash,format=raw,file=$LOG_DIR/vars-$run.fd"
        nvme_img="$LOG_DIR/nvme-$run.img"
        pc_extra="-device qemu-xhci,id=xhci
              -drive if=none,id=stick,format=raw,file=$stick_img
              -device usb-storage,bus=xhci.0,drive=stick,removable=on
              -drive if=none,format=raw,file=$nvme_img,id=nvm0
              -device nvme,serial=WYRMTEST,drive=nvm0"
        expect=$(printf '%s\n' "$expect" "Loader: booted from GPT partition" \
            "FS:     FAT32 volume \"WYRMOS TEST\" on ahci1" \
            "FS:     FAT32 volume \"WYRM OS\" on nvme0p1" \
            "Part:   usb0: GPT with 1 partition" \
            "FS:     FAT32 volume \"WYRM OS\" on usb0p1" \
            "Boot:   volume \"WYRM OS\" on usb0p1, the partition the loader was read from" \
            "Exec:   starting HELLO.BIN from usb0p1" "$HELLO_BIN_LINE" \
            "Shell:  type help for the commands" "$SHELL_PROMPT")
        ;;
    virtio)
        # pc only: two virtio block devices over PCI (QEMU's virtio-blk-pci, as on
        # QEMU/KVM and Proxmox), one modern-only and one transitional (QEMU's default),
        # each holding a copy of the test disk (the second one grown, sparse, to 3 TiB, so
        # its capacity needs both halves of the 64-bit field): found through their virtio capabilities,
        # set up, mounted (vblk0, vblk1), and passing the disk self-test's reads. The
        # copies must stay unchanged: OVMF gets its own variable store (without one it
        # writes an NvVars file to a FAT volume it finds on a virtio disk).
        make_args="$make_args KERNEL_TEST=disk"
        build_dir="build/$board-test-disk"
        stick_img="$LOG_DIR/vblk0-$run.img"
        stick2_img="$LOG_DIR/vblk1-$run.img"
        if [ -z "$OVMF_PAIR" ]; then
            echo "  FAIL    boot $run: no UEFI firmware with a separate variable store found"
            status=1
            continue
        fi
        mkdir -p "$LOG_DIR"
        cp "${OVMF_PAIR#*:}" "$LOG_DIR/vars-$run.fd"
        pc_firmware="-drive if=pflash,format=raw,readonly=on,file=${OVMF_PAIR%%:*}
              -drive if=pflash,format=raw,file=$LOG_DIR/vars-$run.fd"
        pc_extra="-drive if=none,id=vd0,format=raw,file=$stick_img
              -device virtio-blk-pci,drive=vd0,disable-legacy=on
              -drive if=none,id=vd1,format=raw,file=$stick2_img
              -device virtio-blk-pci,drive=vd1"
        expect=$(printf '%s\n' "$expect" "1af4:1042 storage, driver virtio-blk" "1af4:1001 storage, driver virtio-blk" \
            "Disk:   vblk0: virtio at 00:02.0, 64 MiB, read-only" \
            "Disk:   vblk1: virtio at 00:03.0, 3145728 MiB, read-only" \
            "FS:     FAT32 volume \"WYRMOS TEST\" on vblk0" \
            "FS:     FAT32 volume \"WYRMOS TEST\" on vblk1" \
            "Self-test: virtio vblk0 reads OK, bad requests and writes refused" \
            "Self-test: virtio vblk1 reads OK, bad requests and writes refused" \
            "Self-test: AHCI disk OK")
        ;;
    usbmouse)
        # pc only: the pointer self-test kernel on a PC without PS/2 (QEMU's i8042=off)
        # with a USB keyboard and a USB boot mouse: the pointer starts in the middle of the
        # 1280x800 screen; two moves and a left press, then a move far past the left edge
        # and a right press, must be seen at exactly these positions.
        type_when="Self-test: pointer ready"
        pointer_steps="move:100,50 move:-30,20 click:left move:-2000,0 click:right"
        machine_opts=",i8042=off"
        make_args="$make_args KERNEL_TEST=pointer"
        build_dir="build/$board-test-pointer"
        pc_extra="-device qemu-xhci,id=xhci -device usb-kbd,bus=xhci.0
              -device usb-mouse,bus=xhci.0"
        expect=$(printf '%s\n' "$expect" | grep -vF "PS/2 keyboard (i8042)")
        expect=$(printf '%s\n' "$expect" \
            "USB:    port 5, high speed: 0627:0001, USB 2.00, class 00/00/00, keyboard" \
            "USB:    port 6, high speed: 0627:0001, USB 2.00, class 00/00/00, mouse" \
            "Self-test: pointer ready at 640,400" \
            "Self-test: pointer press 1 at 710,470, buttons 1" \
            "Self-test: pointer press 2 at 0,470, buttons 2" "Self-test: pointer done")
        ;;
    xhciacpi)
        # virt only: the xHCI driver on a register block named by ACPI (PNP0D10), as
        # on ARM laptops, whose USB controllers are not on PCI. QEMU's AArch64 machine
        # cannot add ACPI tables, so the self-test kernel hands the PCI controller's
        # registers to that path instead of the PCI one, first without a _CCA (refused:
        # its DMA may not be coherent), then with _CCA One; the keyboard and the test
        # disk as a USB stick must be set up through it, and the stick's volume mounted.
        make_args="$make_args KERNEL_TEST=xhci-acpi"
        build_dir="build/$board-test-xhci-acpi"
        virt_pci_direct="-device qemu-xhci,id=xhci -device usb-kbd,bus=xhci.0
              -device usb-storage,bus=xhci.0,drive=disk0"
        expect=$(printf '%s\n' "$expect" | grep -vF -e "virtio: 32 slots" \
            -e "Keys:   QEMU" -e "Disk:   virtio block device at 0x" \
            -e "131072 sectors (65536 KiB)" -e " on vda")
        expect=$(printf '%s\n' "$expect" "virtio: 32 slots, 0 in use" \
            "USB:    xHCI controller at 0x0000000010000000 (ACPI) not used (no _CCA)" \
            "USB:    xHCI 1.0 at 0x0000000010000000 (ACPI), 8 ports, 64 slots; 2 of 2 devices set up" \
            "USB:    port 2, super speed: 46f4:0001, storage" \
            'Disk:   usb0: "QEMU QEMU HARDDISK", 64 MiB in 512-byte blocks, read-only' \
            "USB:    port 5, high speed: 0627:0001, keyboard" \
            "PCI:    00:01.0 1b36:000d USB, driver xhci, as ACPI" \
            'FS:     FAT32 volume "WYRMOS TEST" on usb0') # last: the run waits for it
        ;;
    vconsole)
        # virt only: a virtio console over PCI, as Apple's Virtualization framework
        # gives a virtual machine its serial port. Typed bytes come in through it
        # (QEMU reads them from a file) and must reach the shell; from the moment it is
        # found, everything the kernel writes must go out through it too.
        vcon_log="$LOG_DIR/vcon-$run.log"
        vcon_in="$LOG_DIR/vcon-$run.in"
        rm -f "$vcon_log"
        printf 'version\necho vcon-X\bok\n' > "$vcon_in"
        virt_pci_direct="-device virtio-blk-pci,drive=disk0,addr=0x2,disable-legacy=on
              -device virtio-serial-pci,addr=0x3 -device virtconsole,chardev=vc
              -chardev file,id=vc,path=$vcon_log,input-path=$vcon_in"
        expect=$(printf '%s\n' "$expect" | grep -vF -e "virtio: 32 slots" \
            -e "Keys:   QEMU" -e "Disk:   virtio block device at 0x")
        # The boot report from before the console was found is replayed to it.
        vcon_expect=$(printf '%s\n' "$BANNER" "Board:  qemu-virt" \
            "Serial: virtio console at 00:03.0, also the console" \
            "PCI:    00:03.0 1af4:1003 other, driver virtio-console" \
            "$HELLO_BIN_LINE" "${SHELL_PROMPT}version" "$BANNER" "vcon-ok")
        expect=$(printf '%s\n' "$expect" "virtio: 32 slots, 0 in use" \
            "Disk:   virtio block device at 00:02.0, 131072 sectors (65536 KiB)" \
            "$vcon_expect") # last: the run waits for it
        ;;
    usbtablet)
        # as usbmouse with QEMU's USB tablet (UTM's pointer), which has no boot
        # protocol: the driver must read its report descriptor and place the pointer
        # where the tablet is (QEMU's range 0 to 32767 over the screen): the middle,
        # then the bottom left corner. virt: started without firmware, the test disk as
        # a USB stick, on its 1024x768 screen; pc: on the 1280x800 one. A last move to the
        # right side: the screen dump must show the arrow there (outline at its tip and
        # on its right edge, fill inside), and the background again where it was before:
        # the bottom left corner and, in the middle, a pixel of the gap between two
        # character cells that was inside the arrow.
        type_when="Self-test: pointer ready"
        pointer_steps="abs:16384,16384 click:left abs:0,32767 click:right abs:30000,24576"
        if [ "$board" = virt ]; then
            px=936 py=575 old_x=515 old_y=393 corner_y=767
        else
            px=1170 py=599 old_x=647 old_y=409 corner_y=799
        fi
        screen_pixels="$px,$py=000000 $((px + 1)),$((py + 5))=ffffff
            $((px + 5)),$((py + 10))=ffffff $((px + 11)),$((py + 11))=000000
            0,$corner_y=$CONSOLE_BG $old_x,$old_y=$CONSOLE_BG"
        if [ "$board" = virt ]; then
            make_args="$make_args KERNEL_TEST=pointer"
            build_dir="build/$board-test-pointer"
            virt_pci_direct="-device qemu-xhci,id=xhci -device usb-kbd,bus=xhci.0
              -device usb-tablet,bus=xhci.0 -device usb-storage,bus=xhci.0,drive=disk0"
            expect=$(printf '%s\n' "$expect" | grep -vF -e "virtio: 32 slots" \
                -e "Keys:   QEMU" -e "Disk:   virtio block device at 0x" \
                -e "131072 sectors (65536 KiB)" -e " on vda")
            expect=$(printf '%s\n' "$expect" "virtio: 32 slots, 0 in use" \
                "USB:    xHCI 1.0 at 00:01.0, 8 ports, 64 slots; 3 of 3 devices set up" \
                "USB:    port 3, super speed: 46f4:0001, storage" \
                "USB:    port 5, high speed: 0627:0001, keyboard" \
                "USB:    port 6, high speed: 0627:0001, tablet" \
                'FS:     FAT32 volume "WYRMOS TEST" on usb0' \
                "Self-test: pointer ready at 512,384" \
                "Self-test: pointer press 1 at 511,383, buttons 1" \
                "Self-test: pointer press 2 at 0,767, buttons 2" "Self-test: pointer done")
        else
        machine_opts=",i8042=off"
        make_args="$make_args KERNEL_TEST=pointer"
        build_dir="build/$board-test-pointer"
        pc_extra="-device qemu-xhci,id=xhci -device usb-kbd,bus=xhci.0
              -device usb-tablet,bus=xhci.0"
        expect=$(printf '%s\n' "$expect" | grep -vF "PS/2 keyboard (i8042)")
        expect=$(printf '%s\n' "$expect" \
            "USB:    port 5, high speed: 0627:0001, USB 2.00, class 00/00/00, keyboard" \
            "USB:    port 6, high speed: 0627:0001, USB 2.00, class 00/00/00, tablet" \
            "Self-test: pointer ready at 640,400" \
            "Self-test: pointer press 1 at 639,399, buttons 1" \
            "Self-test: pointer press 2 at 0,799, buttons 2" "Self-test: pointer done")
        fi
        ;;
    sata)
        # virt only: started without firmware, an AHCI controller with an empty CD drive
        # on port 0 and the test disk on port 1 (the only disk): the CD must be skipped by
        # its signature, which the controller reports only once FIS receive is on, and
        # the disk mounted and HELLO.BIN started from it.
        virt_pci_direct="-device ich9-ahci,id=ahci -device ide-cd,bus=ahci.0
              -device ide-hd,drive=disk0,bus=ahci.1"
        expect=$(printf '%s\n' "$expect" | grep -vF -e "virtio: 32 slots" \
            -e "Keys:   QEMU" -e "Disk:   virtio block device at 0x" \
            -e "131072 sectors (65536 KiB)" -e " on vda")
        expect=$(printf '%s\n' "$expect" "virtio: 32 slots, 0 in use" \
            'Disk:   ahci0: "QEMU HARDDISK", 64 MiB, read-only' \
            "PCI:    00:01.0 8086:2922 SATA (AHCI), driver ahci" \
            'FS:     FAT32 volume "WYRMOS TEST" on ahci0' \
            "Exec:   starting HELLO.BIN from ahci0" "$HELLO_BIN_LINE" \
            "Shell:  type help for the commands" "$SHELL_PROMPT") # last: waited for
        ;;
    usbkbd)
        if [ "$board" = virt ]; then
            # virt: started without firmware, with an xHCI controller holding a USB
            # keyboard and the test disk as a USB stick (the only disk): the kernel must
            # place the controller's BAR, set both up, mount the stick, and a typed line
            # must come back exactly through the keyboard's boot reports.
            type_when="Self-test: keyboard ready"
            type_text="$KEYS_TEXT\n"
            type_device=slow
            make_args="$make_args KERNEL_TEST=keyboard"
            build_dir="build/$board-test-keyboard"
            virt_pci_direct="-device qemu-xhci,id=xhci -device usb-kbd,bus=xhci.0
              -device usb-storage,bus=xhci.0,drive=disk0"
            expect=$(printf '%s\n' "$expect" | grep -vF -e "virtio: 32 slots" \
                -e "Keys:   QEMU" -e "Disk:   virtio block device at 0x" \
                -e "131072 sectors (65536 KiB)" -e " on vda")
            expect=$(printf '%s\n' "$expect" "virtio: 32 slots, 0 in use" \
                "USB:    xHCI 1.0 at 00:01.0, 8 ports, 64 slots; 2 of 2 devices set up" \
                "USB:    port 2, super speed: 46f4:0001, storage" \
                'Disk:   usb0: "QEMU QEMU HARDDISK", 64 MiB in 512-byte blocks, read-only' \
                "USB:    port 5, high speed: 0627:0001, keyboard" \
                "PCI:    00:01.0 1b36:000d USB, driver xhci" \
                'FS:     FAT32 volume "WYRMOS TEST" on usb0' \
                "Self-test: keyboard ready" "Self-test: keyboard got \"$KEYS_TEXT\" (0 dropped)")
        else
        # pc: the keyboard self-test kernel on a PC without PS/2 (QEMU's i8042=off)
        # and with two USB keyboards (high and full speed): a typed line must come back
        # exactly, through boot reports polled on the timer tick. QEMU sends keys to the
        # keyboard added last, the full-speed one; typed with pauses between changes so
        # no report is skipped.
        type_when="Self-test: keyboard ready"
        type_text="$KEYS_TEXT\n"
        type_device=slow
        machine_opts=",i8042=off"
        make_args="$make_args KERNEL_TEST=keyboard"
        build_dir="build/$board-test-keyboard"
        pc_extra="-device qemu-xhci,id=xhci -device usb-kbd,bus=xhci.0,id=usbkbd1
              -device usb-kbd,bus=xhci.0,usb_version=1,id=usbkbd2"
        expect=$(printf '%s\n' "$expect" | grep -vF "PS/2 keyboard (i8042)")
        expect=$(printf '%s\n' "$expect" \
            "USB:    port 5, high speed: 0627:0001, USB 2.00, class 00/00/00, keyboard" \
            "USB:    port 6, full speed: 0627:0001, USB 2.00, class 00/00/00, keyboard" \
            "Keys:   no PS/2 keyboard controller" \
            "Self-test: keyboard ready" "Self-test: keyboard got \"$KEYS_TEXT\" (0 dropped)")
        fi
        ;;
    virtkbd)
        # pc only: the keyboard self-test kernel on a PC without PS/2 (QEMU's i8042=off)
        # with a virtio tablet (an input device without letter keys, which must be left
        # alone) and a virtio keyboard over PCI: a typed line must come back exactly,
        # through the event queue polled on the timer tick.
        type_when="Self-test: keyboard ready"
        type_text="$KEYS_TEXT\n"
        machine_opts=",i8042=off"
        make_args="$make_args KERNEL_TEST=keyboard"
        build_dir="build/$board-test-keyboard"
        pc_extra="-device virtio-tablet-pci,addr=02.0 -device virtio-keyboard-pci,addr=03.0"
        expect=$(printf '%s\n' "$expect" | grep -vF "PS/2 keyboard (i8042)")
        expect=$(printf '%s\n' "$expect" \
            "PCI:    00:02.0 1af4:1052 other, driver virtio-input could not use it" \
            "PCI:    00:03.0 1af4:1052 other, driver virtio-input" \
            "Keys:   virtio input 00:02.0 not used (not a keyboard)" \
            "Keys:   virtio keyboard \"QEMU Virtio Keyboard\" at 00:03.0, polled" \
            "Keys:   no PS/2 keyboard controller" \
            "Self-test: keyboard ready" "Self-test: keyboard got \"$KEYS_TEXT\" (0 dropped)")
        ;;
    nvme)
        if [ "$board" = virt ]; then
            # virt: started without firmware, the test disk on an NVMe SSD as the only
            # disk: the kernel must place its BAR, take it over, mount it and start
            # HELLO.BIN from it.
            virt_pci_direct="-device nvme,serial=WYRMTEST,drive=disk0"
            expect=$(printf '%s\n' "$expect" | grep -vF -e "virtio: 32 slots" \
                -e "Keys:   QEMU" -e "Disk:   virtio block device at 0x" \
                -e "131072 sectors (65536 KiB)" -e " on vda")
            expect=$(printf '%s\n' "$expect" "virtio: 32 slots, 0 in use" \
                "PCI:    set up without firmware: 0 bridge buses, memory window 0x0000000010000000, 751 MiB" \
                "PCI:    2 devices, configuration space at 0x0000004010000000, buses 0-255" \
                'Disk:   nvme0: "QEMU NVMe Ctrl", 64 MiB in namespace 1, 512-byte sectors, read-only' \
                "PCI:    00:01.0 1b36:0010 NVMe, driver nvme" \
                'FS:     FAT32 volume "WYRMOS TEST" on nvme0' \
                "Exec:   starting HELLO.BIN from nvme0" "$HELLO_BIN_LINE" \
                "Shell:  type help for the commands" "$SHELL_PROMPT") # last: waited for
        else
        # pc: an NVMe SSD (QEMU's nvme device) holding a copy of the boot disk image
        # (make BOARD=pc image) must be reset, identified and read: its GPT checked and the
        # FAT32 volume in its partition mounted. The copy must stay unchanged:
        # OVMF gets a variable store of its own (without one it keeps its variables in a
        # file on the EFI system partition, and it may boot from the SSD).
        # The disk self-test kernel also reads it directly: multi-page reads must equal
        # single-sector reads, and bad requests and writes must be refused.
        make_args="$make_args KERNEL_TEST=disk all image"
        build_dir="build/$board-test-disk"
        nvme_img="$LOG_DIR/nvme-$run.img"
        if [ -z "$OVMF_PAIR" ]; then
            echo "  FAIL    boot $run: no UEFI firmware with a separate variable store found"
            status=1
            continue
        fi
        mkdir -p "$LOG_DIR"
        cp "${OVMF_PAIR#*:}" "$LOG_DIR/vars-$run.fd"
        pc_firmware="-drive if=pflash,format=raw,readonly=on,file=${OVMF_PAIR%%:*}
              -drive if=pflash,format=raw,file=$LOG_DIR/vars-$run.fd"
        pc_extra="-drive if=none,format=raw,file=$nvme_img,id=nvm0
              -device nvme,serial=WYRMTEST,drive=nvm0"
        expect=$(printf '%s\n' "$expect" "1b36:0010 NVMe, driver nvme" \
            "Disk:   nvme0: \"QEMU NVMe Ctrl\", 64 MiB in namespace 1, 512-byte sectors, read-only" \
            "Part:   nvme0: GPT with 1 partition" \
            "FS:     FAT32 volume \"WYRM OS\" on nvme0p1" \
            "Self-test: NVMe nvme0 reads OK, bad requests and writes refused")
        fi
        ;;
    image | vhd)
        # pc only: OVMF must boot the loader from the GPT disk image (make BOARD=pc image),
        # as on a USB stick, instead of from the folder; the image must stay unchanged.
        # vhd: the same disk as the fixed-size VHD VirtualBox uses, read through QEMU's
        # VHD ("vpc") driver, which must find the footer and give the full 64 MiB (the
        # backup GPT is in the last sector).
        make_args="$make_args all image"
        pc_boot="$build_dir/wyrm-pc.img"
        if [ "$variant" = vhd ]; then
            pc_boot="$build_dir/wyrm-pc.vhd"
            pc_boot_fmt=vpc
        fi
        if [ -z "$OVMF_PAIR" ]; then
            echo "  FAIL    boot $run: no UEFI firmware with a separate variable store found"
            status=1
            continue
        fi
        mkdir -p "$LOG_DIR"
        cp "${OVMF_PAIR#*:}" "$LOG_DIR/vars-$run.fd"
        pc_firmware="-drive if=pflash,format=raw,readonly=on,file=${OVMF_PAIR%%:*}
              -drive if=pflash,format=raw,file=$LOG_DIR/vars-$run.fd"
        # The kernel must find the EFI system partition through the GPT, mount it and
        # start HELLO.BIN from it.
        expect=$(printf '%s\n' "$expect" "Part:   ahci0: GPT with 1 partition" \
            "FS:     FAT32 volume \"WYRM OS\" on ahci0p1" \
            "Boot:   volume \"WYRM OS\" on ahci0p1, the partition the loader was read from" \
            "Exec:   starting HELLO.BIN from ahci0p1" "$HELLO_BIN_LINE" \
            "Shell:  type help for the commands" "$SHELL_PROMPT")
        ;;
    uefi | uefiimage | uefidt | uefibad | uefigic3 | uefipci | uefiboot | uefihvf | uefisata)
        # virt only: the AArch64 UEFI loader on edk2; only uefidt starts the kernel.
        # (edk2's vendor string varies: "EDK II" from Homebrew, "Debian distribution of
        # EDK II".)
        make_args="BOARD=virt uefi"
        uefi_aa64=1
        # edk2 takes several seconds to start before the loader runs (6 to 8 of the 10
        # here, more on slower machines such as the CI's), as on the pc: allow longer
        timeout=$((timeout + 10))
        if [ "$variant" = uefihvf ]; then
            if [ "$(sysctl -n kern.hv_support 2>/dev/null)" != 1 ] ||
                ! $QEMU -accel help 2>/dev/null | grep -qx hvf; then
                echo "  SKIP    boot $run: no Apple hypervisor (hvf) on this host"
                continue
            fi
            virt_cpu="-accel hvf -cpu host"
        fi
        if [ "$variant" = uefiimage ] || [ "$variant" = uefiboot ] ||
            [ "$variant" = uefihvf ] || [ "$variant" = uefisata ]; then
            make_args="$make_args image"
            uefi_drive="build/virt/wyrm-arm64.img"
        fi
        boots=0
        if [ -z "$UEFI_FW_AA64" ]; then
            echo "  FAIL    boot $run: no UEFI firmware for AArch64 found"
            status=1
            continue
        fi
        tables="Tables: ACPI 0x"
        screen="Loader: screen 800x600 at 0x"
        [ "$variant" = uefibad ] || boots=1
        if [ "$variant" = uefidt ]; then
            machine_opts=",acpi=off"
            tables="Tables: ACPI none, device tree 0x"
        fi
        gicline="GIC:    v2, distributor at 0x0000000008000000, CPU interface at 0x0000000008010000, 1 CPU (MADT)"
        if [ "$variant" = uefigic3 ] || [ "$variant" = uefihvf ]; then
            machine_opts=",gic-version=3"
            gicline="GIC:    v3, distributor at 0x0000000008000000, redistributors at 0x00000000080a0000, 1 CPU (MADT)"
        fi
        expect=$(printf '%s\n' \
            "$(sed -n 's/^#define WYRM_NAME *"\(.*\)"/\1/p' include/version.h) UEFI loader" \
            "(AArch64)" "UEFI:   2." ", firmware " "EDK II" \
            " MiB free in the firmware's memory map" "$tables" "$screen")
        if [ "$variant" = uefibad ]; then
            # A copy of the ESP folder with the kernel changed (made below).
            refused=$LOG_DIR/esp-$run
            uefi_esp=$refused
            forbid="Loader: kernel \WYRM\KERNEL.ELF"
            expect=$(printf '%s\n' "$expect" \
                "Loader: the kernel's signature is not valid (refusing a changed kernel), halting")
        else
            expect=$(printf '%s\n' "$expect" \
                "Loader: kernel signature OK (SLH-DSA-SHAKE-256s, key " \
                'Loader: kernel \WYRM\KERNEL.ELF, ' \
                ", entry 0x0000000040080000")
            if [ "$variant" = uefidt ]; then
                expect=$(printf '%s\n' "$expect" \
                    "Loader: leaving UEFI, starting the kernel with the device tree" \
                    "$(common_expect virt | grep -vF -e "$(board_pages virt)" -e "Screen: " \
                        -e "Console: ")" \
                    "UEFI:   memory map from the loader, " " KiB kept for the firmware" \
                    "(4 KB each), from the UEFI memory map in " "$(random_expect virt)" \
                    "Screen: 800x600 from UEFI (GOP), 32-bit pixels at 0x" \
                    "Console: 66x30 characters on the screen" \
                    "$(first_program_expect virt)")
            else
                # ACPI only: the kernel finds its RAM in the UEFI memory map, its serial
                # port, GIC and timer in the ACPI tables and its virtio disk and keyboard
                # in the DSDT, and starts HELLO.BIN from that disk. The PCI Express
                # devices come from the MCFG's configuration space, with the device
                # behind the root port on the bus the firmware gave it; the ESP folder is
                # a virtio PCI disk at 00:01.0.
                virt_extra=$VIRT_PCI_DEVICES
                expect=$(printf '%s\n' "$expect" \
                    "PCI:    5 devices, configuration space at 0x0000004010000000, buses 0-255 (MCFG)" \
                    "PCI:    00:01.0 1af4:1001 storage, no driver" \
                    "PCI:    00:02.0 1b36:000c PCI bridge, needs no driver" \
                    "Random: 256 bits from virtio-rng at 00:03.0, keys allowed" \
                    "PCI:    00:03.0 1af4:1005 other, driver virtio-rng" \
                    "PCI:    01:00.0 1af4:1044 other, no driver" \
                    "Loader: leaving UEFI, starting the kernel with the ACPI tables" \
                    "$BANNER" "Board:  $(board_name virt)" "EL:     1" \
                    "DTB:    not passed by the loader" " MiB in " " regions, from the UEFI memory map" \
                    "UEFI:   memory map from the loader, " " KiB kept for the firmware" \
                    "(4 KB each), from the UEFI memory map in " "MMU:    on, caches on" \
                    "$(random_expect rpi4)" \
                    "ACPI:   revision 2, OEM BOCHS , " " tables: FACP APIC " " GTDT " " SPCR " \
                    "Serial: PL011 at 0x0000000009000000, GSI 33 (SPCR), the console; first written now, the report before it replayed" \
                    "$gicline" \
                    "Screen: 800x600 from UEFI (GOP), 32-bit pixels at 0x" \
                    "Console: 66x30 characters on the screen" "Hello from Wyrm OS!" \
                    "Timer:  100 Hz tick" " ms, ticking" "Timer:  EL1 physical timer on GSI 30, level, active high (GTDT)" \
                    "virtio: 32 slots, 2 in use (DSDT)" "Keys:   QEMU Virtio Keyboard at 0x" \
                    "Disk:   virtio block device at 0x" "131072 sectors (65536 KiB)" \
                    'FS:     FAT32 volume "WYRMOS TEST" on vda' "$(first_program_expect virt)")
                if [ "$variant" = uefipci ] || [ "$variant" = uefiboot ] ||
                    [ "$variant" = uefihvf ] || [ "$variant" = uefisata ]; then
                    # Only PCI devices: the disk and the keyboard as virtio over PCI,
                    # their registers in the 64-bit windows the firmware put above
                    # 512 GB, so the 48-bit address space must reach them.
                    virt_extra=
                    virt_pci_only=1
                    expect=$(printf '%s\n' "$expect" | grep -vF -e "PCI:    " \
                        -e "virtio: 32 slots" -e "Keys:   QEMU" -e "Disk:   virtio block device at 0x" \
                        -e "bits from virtio-rng")
                    expect=$(printf '%s\n' "$expect" \
                        "PCI:    4 devices, configuration space at 0x0000004010000000, buses 0-255 (MCFG)" \
                        "PCI:    2 memory windows: 0x0000000010000000 751 MiB 0x0000008000000000 524288 MiB" \
                        "MMU:    on, caches on, W^X, 48-bit identity map" \
                        "virtio: 32 slots, 0 in use (DSDT)" \
                        "Disk:   virtio block device at 00:01.0, 131072 sectors (65536 KiB)" \
                        'Keys:   virtio keyboard "QEMU Virtio Keyboard" at 00:02.0, polled' \
                        "PCI:    00:01.0 1af4:1042 storage, driver virtio-blk" \
                        "PCI:    00:02.0 1af4:1052 other, driver virtio-input" \
                        "PCI:    00:04.0 1af4:1001 storage, no driver" \
                        "$(first_program_expect virt)") # last: the run waits for it
                fi
                if [ "$variant" = uefipci ]; then
                    # A network card over PCI too, its BAR placed by the firmware, as UTM
                    # gives it: found, and an address from DHCP before the first program.
                    virt_pci_net="-netdev user,id=n0 -device virtio-net-pci,netdev=n0,addr=0x5"
                    timeout=$((timeout + 10)) # DHCP at boot
                    expect=$(printf '%s\n' "$expect" | grep -vF -e "PCI:    4 devices" \
                        -e "$(first_program_expect virt)")
                    expect=$(printf '%s\n' "$expect" \
                        "PCI:    5 devices, configuration space at 0x0000004010000000, buses 0-255 (MCFG)" \
                        "Net:    virtio-net at 00:05.0, address 52:54:00:12:34:56, link up" \
                        "PCI:    00:05.0 1af4:1000 network, driver virtio-net" \
                        "Net:    address 10.0.2.15/24 from DHCP server 10.0.2.2, lease 86400 s" \
                        "$(first_program_expect virt)")
                fi
                if [ "$variant" = uefiboot ] || [ "$variant" = uefihvf ]; then
                    # The disk image alone, at 00:01.0: its GPT partition is the volume.
                    # A virtio entropy device at 00:03.0 seeds the random generator, as
                    # the processor has no random number instruction.
                    virt_image_only=1
                    expect=$(printf '%s\n' "$expect" | grep -vF -e "PCI:    4 devices" \
                        -e "PCI:    00:04.0" -e 'FS:     FAT32 volume "WYRMOS TEST"' \
                        -e "Exec:   starting" -e "$HELLO_BIN_LINE" -e "Shell:  type help" \
                        -e "$SHELL_PROMPT")
                    expect=$(printf '%s\n' "$expect" \
                        "PCI:    4 devices, configuration space at 0x0000004010000000, buses 0-255 (MCFG)" \
                        "Random: 256 bits from virtio-rng at 00:03.0, keys allowed" \
                        "PCI:    00:03.0 1af4:1005 other, driver virtio-rng" \
                        "Loader: booted from GPT partition " "Part:   vda: GPT with 1 partition" \
                        'Boot:   volume "WYRM OS" on vdap1, the partition the loader was read from' \
                        "Exec:   starting HELLO.BIN from vdap1" "$HELLO_BIN_LINE" \
                        "Shell:  type help for the commands" "$SHELL_PROMPT")
                fi
                if [ "$variant" = uefisata ]; then
                    # As a Parallels Desktop virtual machine on an Apple Silicon Mac,
                    # which has no NVMe there (Parallels KB 128914): the disk image on
                    # SATA (AHCI), a USB keyboard and tablet, an entropy device. QEMU's
                    # edk2 has no SATA driver, so the loader comes from the ESP folder
                    # at 00:04.0; the kernel must find the image's GPT partition on the
                    # SATA disk and start HELLO.BIN from it.
                    virt_pci_only=
                    virt_sata=1
                    expect=$(printf '%s\n' "$expect" | grep -vF -e "PCI:    4 devices" \
                        -e "Disk:   virtio block device" -e "Keys:   virtio keyboard" \
                        -e "131072 sectors (65536 KiB)" \
                        -e "PCI:    00:01.0" -e "PCI:    00:02.0" \
                        -e 'FS:     FAT32 volume "WYRMOS TEST"' -e "Exec:   starting" \
                        -e "$HELLO_BIN_LINE" -e "Shell:  type help" -e "$SHELL_PROMPT")
                    expect=$(printf '%s\n' "$expect" \
                        "PCI:    5 devices, configuration space at 0x0000004010000000, buses 0-255 (MCFG)" \
                        'Disk:   ahci0: "QEMU HARDDISK", 64 MiB, read-only' \
                        "USB:    xHCI 1.0 at 00:02.0, 8 ports, 64 slots; 2 of 2 devices set up" \
                        "USB:    port 5, high speed: 0627:0001, keyboard" \
                        "USB:    port 6, high speed: 0627:0001, tablet" \
                        "Random: 256 bits from virtio-rng at 00:03.0, keys allowed" \
                        "PCI:    00:01.0 8086:2922 SATA (AHCI), driver ahci" \
                        "PCI:    00:02.0 1b36:000d USB, driver xhci" \
                        "PCI:    00:03.0 1af4:1005 other, driver virtio-rng" \
                        "Loader: not booted from a GPT partition" \
                        "Part:   ahci0: GPT with 1 partition" \
                        'FS:     FAT32 volume "WYRM OS" on ahci0p1' \
                        "Exec:   starting HELLO.BIN from ahci0p1" "$HELLO_BIN_LINE" \
                        "Shell:  type help for the commands" "$SHELL_PROMPT")
                fi
                if [ "$variant" = uefihvf ]; then
                    # The host's processor decides whether there is a random number
                    # instruction (RNDR), so the first seeding line is not checked; the
                    # virtio entropy device's line is.
                    expect=$(printf '%s\n' "$expect" | grep -vF "$(random_expect rpi4)")
                fi
            fi
        fi
        ;;
    badsig | nosig | otherkey)
        # pc only: the loader must stop before the kernel runs, on a copy of the ESP
        # folder made below; it says why on COM1 and halts. Only its own lines are
        # expected (no kernel boots: boots=0).
        refused=$LOG_DIR/esp-$run
        pc_boot="fat:rw:$refused"
        boots=0
        forbid="Loader: left UEFI"
        case "$variant" in
        nosig) why='Loader: no kernel signature \WYRM\KERNEL.SIG (refusing an unsigned kernel), halting' ;;
        *) why="Loader: the kernel's signature is not valid (refusing a changed kernel), halting" ;;
        esac
        expect=$(printf '%s\n' \
            "$(sed -n 's/^#define WYRM_NAME *"\(.*\)"/\1/p' include/version.h) UEFI loader" \
            "UEFI:   2." "$why")
        ;;
    fullhd)
        # pc only: a display whose own size is 1920x1080 (QEMU's VGA with that preferred
        # mode in its EDID), which OVMF starts in: the console must draw its text at
        # scale 3 (106x36 characters) in the smooth Wyrm Sans, and the screen check
        # compares it with the host's rendering at that size (kernel/fbcon.c and
        # lib/stroke.c built for the host).
        pc_extra="-vga none -device VGA,xres=1920,yres=1080"
        expect=$(printf '%s\n' "$expect" | grep -vF "Console: 106x40 characters")
        expect=$(printf '%s\n' "$expect" "Screen: 1920x1080, 32-bit XRGB pixels at 0x" \
            "Console: 106x36 characters on the screen in Wyrm Sans" "$(first_program_expect pc)")
        ;;
    smalldesk)
        # pc only: an 800x600 screen (as UTM gives): the desktop's console window takes
        # 3/4 of the width, still 64 characters or more, and the wallpaper shows beside it.
        pc_extra="-vga none -device VGA,xres=800,yres=600"
        type_when="$SHELL_PROMPT"
        type_text='desktop\n'
        expect=$(printf '%s\n' "$expect" | grep -vF "Console: 106x40 characters")
        expect=$(printf '%s\n' "$expect" "Screen: 800x600, 32-bit XRGB pixels at 0x" \
            "$(first_program_expect pc)" \
            "${SHELL_PROMPT}desktop" "Desktop: the console is in a window, 99x44 characters")
        ;;
    basecpu)
        # pc only: QEMU's basic x86_64 CPU has NX but none of the newer protections.
        # Its hypervisor bit is cleared, as on a real PC: no hypervisor may be named.
        pc_cpu=qemu64,-hypervisor
        expect=$(printf '%s\n' "$expect" | grep -vF "$PC_VM_LINE")
        expect=$(printf '%s\n' "$expect" "VM:     no hypervisor reported" "NX on, SMEP unsupported, SMAP unsupported, UMIP unsupported" \
            "Random: no strong source, keys refused" "$(first_program_expect pc)")
        ;;
    el2)
        machine_opts=",virtualization=on"
        expect=$(printf '%s\n' "$expect" "$(random_expect "$board")" \
            "$(first_program_expect "$board")")
        ;;
    gic3)
        # virt only: a GICv3 machine, entered at EL2 (EL2 must let EL1 use the GICv3's
        # system registers); the normal boot must reach the shell with its devices'
        # interrupts on the GICv3.
        machine_opts=",gic-version=3,virtualization=on"
        expect=$(printf '%s\n' "$expect" \
            "GIC:    v3, distributor at 0x0000000008000000, this core's redistributor at 0x00000000080a0000" \
            "$(random_expect "$board")" "$(first_program_expect "$board")")
        ;;
    irqgic3)
        # virt only: the interrupt self-test (as irq) on a GICv3.
        machine_opts=",gic-version=3"
        make_args="$make_args KERNEL_TEST=irq"
        build_dir="build/$board-test-irq"
        expect=$(printf '%s\n' "$expect" "GIC:    v3, " "Self-test: IRQ 1 received and returned" \
            "has no handler; disabling it" "reported once and disabled")
        ;;
    fault)
        make_args="$make_args KERNEL_TEST=fault"
        build_dir="build/$board-test-fault"
        if [ "$board" = pc ]; then
            # CS 0x8 and SS 0x10 are our GDT's selectors, not the firmware's.
            expect=$(printf '%s\n' "$expect" \
                "*** Unexpected exception: #UD Invalid opcode (vector 6)" \
                "CS: 0x8 " "SS: 0x10" "*** System halted.")
        else
            expect=$(printf '%s\n' "$expect" \
                "*** Unexpected exception: Synchronous (current EL, SP_ELx)" \
                "EC=0x3c Breakpoint (BRK)" \
                "*** System halted.")
        fi
        ;;
    stack)
        # pc only: the report must come from the double fault's own stack.
        make_args="$make_args KERNEL_TEST=stack"
        build_dir="build/$board-test-stack"
        expect=$(printf '%s\n' "$expect" \
            "*** Unexpected exception: #DF Double fault (vector 8)" \
            "RSP:      0x8000000000000000" "*** System halted.")
        ;;
    ioapic)
        # pc only: the 8254's ISA IRQ 0 must arrive through the I/O APIC on the GSI the
        # MADT names (2 in QEMU), and stop once masked.
        make_args="$make_args KERNEL_TEST=ioapic"
        build_dir="build/$board-test-ioapic"
        expect=$(printf '%s\n' "$expect" \
            "Self-test: I/O APIC delivered ISA IRQ 0 on vector 50 and masked it")
        ;;
    guard)
        # pc only: a push into the page below the boot stack must fault (CR2 in that page)
        # and end in a double fault, since the page fault's frame cannot be pushed either.
        make_args="$make_args KERNEL_TEST=guard"
        build_dir="build/$board-test-guard"
        expect=$(printf '%s\n' "$expect" \
            "*** Unexpected exception: #DF Double fault (vector 8)" "*** System halted.")
        ;;
    smash)
        make_args="$make_args KERNEL_TEST=smash"
        build_dir="build/$board-test-smash"
        expect=$(printf '%s\n' "$expect" \
            "Self-test: overflowing a 16-byte stack buffer by 48 bytes" \
            "*** Stack smashing detected: a buffer overflow overwrote the stack canary" \
            "*** System halted.")
        ;;
    heapsmash)
        make_args="$make_args KERNEL_TEST=heapsmash"
        build_dir="build/$board-test-heapsmash"
        expect=$(printf '%s\n' "$expect" \
            "Self-test: overflowing a 48-byte heap block into its freed neighbour" \
            "*** Heap corrupted: free block 0x" "was overwritten" "*** System halted.")
        ;;
    kstack)
        make_args="$make_args KERNEL_TEST=kstack"
        build_dir="build/$board-test-kstack"
        expect=$(printf '%s\n' "$expect" \
            "Self-test: a thread recursing past the end of its stack" \
            "*** Kernel stack overflow: thread " "(deep) ran past the end of its stack" \
            "*** System halted.")
        ;;
    abort)
        make_args="$make_args KERNEL_TEST=abort"
        build_dir="build/$board-test-abort"
        expect=$(printf '%s\n' "$expect" \
            "*** Unexpected exception: Synchronous (current EL, SP_ELx)" \
            "EC=0x25 Data abort from current EL" \
            "FSC:      0x05 Translation fault, level 1" \
            "*** System halted.")
        ;;
    irq)
        make_args="$make_args KERNEL_TEST=irq"
        build_dir="build/$board-test-irq"
        # The test's interrupt: SGI 1 on the GIC, vector 64 (a self-IPI) on a PC.
        vec=1
        [ "$board" = pc ] && vec=64
        expect=$(printf '%s\n' "$expect" "Self-test: IRQ $vec received and returned" \
            "has no handler; disabling it" \
            "reported once and disabled")
        ;;
    timer)
        make_args="$make_args KERNEL_TEST=timer"
        build_dir="build/$board-test-timer"
        expect=$(printf '%s\n' "$expect" "Self-test: timer OK")
        ;;
    rodata)
        make_args="$make_args KERNEL_TEST=rodata"
        build_dir="build/$board-test-rodata"
        if [ "$board" = pc ]; then
            expect=$(printf '%s\n' "$expect" "#PF Page fault (vector 14)" \
                "protection violation, write, kernel mode" "*** System halted.")
        else
            expect=$(printf '%s\n' "$expect" \
                "EC=0x25 Data abort from current EL" \
                "FSC:      0x0f Permission fault, level 3" \
                "*** System halted.")
        fi
        ;;
    nx)
        make_args="$make_args KERNEL_TEST=nx"
        build_dir="build/$board-test-nx"
        if [ "$board" = pc ]; then
            expect=$(printf '%s\n' "$expect" "#PF Page fault (vector 14)" \
                "protection violation, instruction fetch, kernel mode" "*** System halted.")
        else
            expect=$(printf '%s\n' "$expect" \
                "EC=0x21 Instruction abort from current EL" \
                "FSC:      0x0f Permission fault, level 3" \
                "*** System halted.")
        fi
        ;;
    null)
        make_args="$make_args KERNEL_TEST=null"
        build_dir="build/$board-test-null"
        if [ "$board" = pc ]; then
            expect=$(printf '%s\n' "$expect" "#PF Page fault (vector 14)" \
                "page not present, read, kernel mode" "*** System halted.")
        else
            expect=$(printf '%s\n' "$expect" \
                "EC=0x25 Data abort from current EL" \
                "Translation fault" \
                "*** System halted.")
        fi
        ;;
    thread)
        make_args="$make_args KERNEL_TEST=thread"
        build_dir="build/$board-test-thread"
        expect=$(printf '%s\n' "$expect" "Self-test: threads OK (order ABCABCABC")
        ;;
    sched)
        make_args="$make_args KERNEL_TEST=sched"
        build_dir="build/$board-test-sched"
        expect=$(printf '%s\n' "$expect" "Self-test: preemptive scheduler OK")
        ;;
    user)
        make_args="$make_args KERNEL_TEST=user"
        build_dir="build/$board-test-user"
        if [ "$board" = pc ]; then
            # Ring 3: writes to code and reads of the kernel fault; cli is privileged.
            expect=$(printf '%s\n' "$expect" "User:   programs allowed:" \
                "[user] hello from ring 3" "(bad) killed: Page fault" \
                "(peek) killed: Page fault at pc 0x0000004000000007, address 0x0000000000200000" \
                "(priv) killed: General protection")
        else
            expect=$(printf '%s\n' "$expect" "[user] hello from EL0" \
                "(bad) killed: Permission fault, level 3" \
                "(peek) killed: Permission fault, level 3" "(priv) killed: Unknown reason")
        fi
        expect=$(printf '%s\n' "$expect" "[user] bad pointer refused" \
            "[user] unknown call refused" "[user] stack works" \
            "[user] control bytes ?[2J? filtered" \
            "[user] twin kept its own memory" \
            "[user] holding the console permission only" \
            "(perm) denied console" \
            "[user] server answered every request" \
            "[user] client got every reply" \
            "[user] send to an ended program failed" \
            "[user] read HELLO.TXT in pieces" "[user] bad file calls refused" \
            "[user] listed the root directory" \
            "[user] open file limit enforced" "(files) denied files" \
            "[user] files closed to it after dropping the permission")
        # The key store: only with a strong random generator (rpi4 has none yet).
        if [ "$board" = rpi4 ]; then
            expect=$(printf '%s\n' "$expect" \
                "[user] no keys yet: the random generator is not strong")
        else
            expect=$(printf '%s\n' "$expect" "[user] key sealed and opened its data" \
                "[user] changed sealed data refused" \
                "[user] other handles and bad buffers refused" \
                "[user] destroyed key refused" "[user] key limit per program enforced")
        fi
        # Last: the run ends as soon as the last expected line appears.
        # IOTEST.BIN (user/c/iotest.c) from the disk, with input and output areas and
        # no permissions: written input and writes past the output kill it. SPIN.BIN,
        # which spins without calling the kernel, must still be stopped from outside.
        expect=$(printf '%s\n' "$expect" "(IOTEST.BIN) killed" \
            "[user] input and output areas work; writing the input or past the output is refused" \
            "[user] a program that never calls the kernel is stopped from outside")
        expect=$(printf '%s\n' "$expect" "Self-test: user mode OK")
        # The self-test runs about 7 s on a fast machine; the CI's slower one ran past
        # 10 s on rpi4 (only the waiting time changes: every check stays the same).
        timeout=$((timeout + 10))
        ;;
    shell)
        # The normal kernel: commands typed at its shell must give these answers. The
        # machine's clock starts at a known time, so date must print it (within the
        # minute the run takes).
        type_when="$SHELL_PROMPT"
        type_text="date\\n$SHELL_INPUT"
        make build/disk-files/SANS.TTF > /dev/null
        SANS_METRICS=$(sans_facts build/disk-files/SANS.TTF | sed -n 1p)
        SANS_A=$(sans_facts build/disk-files/SANS.TTF | sed -n 2p)
        rtc_base=2026-12-22T21:45:00
        # (ls also lists the programs (HELLO.BIN, CHELLO.BIN, FONTRD.BIN, IOTEST.BIN,
        # WINDOW.BIN, SPIN.BIN) with
        # their sizes: added once built, below.)
        expect=$(printf '%s\n' "$expect" "$(first_program_expect "$board")" \
            "${SHELL_PROMPT}date" "2026-12-22 21:45:" "UTC" \
            "${SHELL_PROMPT}version" "$BANNER" \
            "$(ls_line CONTROL.TXT)" "$(ls_line HELLO.TXT)" "$(ls_line NOTES.TXT)" "13 files" \
            "Hello from the Wyrm OS test disk!" \
            "A file with terminal control bytes: ?[2J? must reach the screen as ?[2J?." \
            "[HELLO.BIN exited with code 42]" \
            "Hello from CHELLO.BIN, written in C!" "7 x 6 = 42" \
            "The argument is three more than a multiple of four." \
            "[CHELLO.BIN exited with code 9]" \
            "SANS.TTF: 95 characters read and checked, 0 missing, 0 unreadable" \
            "$SANS_METRICS" "$SANS_A" \
            "font: HELLO.TXT is not a font the reader can read" "Hi there" \
            "${SHELL_PROMPT}clear" "screen cleared")
        # clear: the screen then holds only what came after it, from its top row (the
        # echo joins its words with one space, so "screen cleared" is its output, not
        # the typed line)
        screen_lines="${SHELL_PROMPT}echo screen  cleared|screen cleared"
        # typing takes a moment per key (tests/send_keys.py): more time for the input
        timeout=$((timeout + 10))
        ;;
    desktop)
        # desktop at the shell: the console moves into a window (frame at 20,40, 800
        # wide, 20 pixels from the bottom), its text still answering; the screen dump
        # must show the desktop above, beside and below it, the frame line, the close
        # button, the title bar and the console's background in the content area. After
        # clear the window's first rows are known: "wyrm> echo in a window", then "in a
        # window": a set and an unset pixel of the first glyph of each (content at 21,72,
        # cells 12x20, glyph pixels 2x2 from the cell's third row) must be there, so
        # text typed after the switch is drawn in the window. The top bar (6 pixels in
        # from the edges, 28 tall) must be glass with its bright edge, clear of its texts
        # in the middle, with the wallpaper just below it. The dock (centred, 6 pixels
        # above the bottom, 72 tall, the ask field then six 48-pixel icons) must be glass,
        # show the field (its line, its panel colour), the Terminal's icon (the second) and
        # the mark under it; the console's window ends above it.
        type_when="$SHELL_PROMPT"
        type_text='desktop\nclear\necho in a window\n'
        [ "$board" = pc ] && type_text='desktop\nclear\necho in a window\nicons\n'
        sw=$SCREEN_W sh_=$SCREEN_H chars=66x30
        [ "$board" = pc ] && sw=1280 sh_=800 chars=66x32
        dx=$(((sw - 560) / 2)) # the dock's left edge: the field and six icons
        expect=$(printf '%s\n' "$expect" "$(first_program_expect "$board")" \
            "${SHELL_PROMPT}desktop" "Desktop: the console is in a window, $chars characters" \
            "${SHELL_PROMPT}echo in a window" "in a window")
        screen_pixels="5,5=$(wall $sw $sh_ light 5 5)
            $((sw - 40)),$((sh_ - 8))=$(wall $sw $sh_ light $((sw - 40)) $((sh_ - 8)))
            $((sw - 6)),400=$(wall $sw $sh_ light $((sw - 6)) 400)
            $((sw / 2)),40=$(glass $sw $sh_ light $((sw / 2)) 40 edge) 38,56=e5484d
            150,50=$(glass $sw $sh_ light 150 50 fill)
            $((sw / 2)),26=$(glass $sw $sh_ light $((sw / 2)) 26 fill)
            $((sw / 2)),6=$(glass $sw $sh_ light $((sw / 2)) 6 edge)
            $((sw / 2)),37=$(wall $sw $sh_ light $((sw / 2)) 37)
            816,$((sh_ - 110))=$CONSOLE_BG 21,78=d0d0d0 23,78=$CONSOLE_BG
            25,94=d0d0d0 21,94=$CONSOLE_BG
            $((dx + 6)),$((sh_ - 42))=$(glass $sw $sh_ light $((dx + 6)) $((sh_ - 42)) fill)
            $((dx + 100)),$((sh_ - 60))=c4c4ce $((dx + 170)),$((sh_ - 44))=f4f4f7
            $((dx + 284)),$((sh_ - 44))=$(icon 1 48 24 24 000000) $((dx + 284)),$((sh_ - 13))=1c1c24"
        timeout=$((timeout + 5))
        # pc: icons opens the Icons window (frame at 706,300, content at 707,332; icon k at
        # 731 + 88k, 356, 64 pixels, on white): Files' folder is white in its middle, the
        # gear's middle shows the hole, an icon's corner shows the white under it, and the
        # Text editor's side is its fade.
        if [ "$board" = pc ]; then
            expect=$(printf '%s\n' "$expect" "${SHELL_PROMPT}icons")
            screen_pixels="$screen_pixels 763,388=$(icon 0 64 32 32 ffffff)
                1203,388=$(icon 5 64 32 32 ffffff) 907,356=ffffff
                910,396=$(icon 2 64 3 40 ffffff)"
        fi
        ;;
    appearance)
        # pc: on the desktop, one appearance command changes all four settings; the
        # shell prints them back. A bad value is refused and changes nothing (the next
        # appearance shows the same). The screen dump must show the dark look: the
        # night wallpaper above and below the console's window, its dark frame line
        # and title bar, the close button, and, just inside the frame's top-left corner,
        # the title bar where round corners would show the desktop (square: 6 pixels).
        # The top bar is dark, frostier glass too, square-cornered (9,9 would be the
        # wallpaper with round corners).
        type_when="$SHELL_PROMPT"
        type_text='desktop\nappearance mode dark accent green corners square font serif glass 30\nappearance mode purple\nappearance glass 101\nappearance\n'
        look="Appearance: mode dark, accent green, corners square, font serif, glass 30"
        expect=$(printf '%s\n' "$expect" "$(first_program_expect "$board")" \
            "${SHELL_PROMPT}desktop" "Desktop: the console is in a window, 66x32 characters" \
            "${SHELL_PROMPT}appearance mode dark accent green corners square font serif glass 30" \
            "$look" "${SHELL_PROMPT}appearance mode purple" \
            "appearance: unknown setting or value (try help)" "${SHELL_PROMPT}appearance glass 101" \
            "appearance: unknown setting or value (try help)" "${SHELL_PROMPT}appearance" \
            "$look")
        screen_pixels="5,5=$(wall 1280 800 dark 5 5) 1240,792=$(wall 1280 800 dark 1240 792)
            1274,400=$(wall 1280 800 dark 1274 400) 640,40=$(glass 1280 800 dark 640 40 edge 30)
            150,50=$(glass 1280 800 dark 150 50 fill 30) 23,43=$(glass 1280 800 dark 23 43 fill 30)
            640,26=$(glass 1280 800 dark 640 26 fill 30) 9,9=$(glass 1280 800 dark 9 9 fill 30)
            38,56=e5484d 816,690=$CONSOLE_BG"
        timeout=$((timeout + 15))
        ;;
    daytime)
        # pc: the clock starts a minute before 07:00 local time (21:59 UTC in the zone
        # +09:00). A bad zone is refused; date gives the local time; "By time of day" is
        # dark now, and at 07:00 the desktop turns light by itself: the shell is told, and
        # the screen dump must show the light desktop and title bar again.
        rtc_base=2026-12-22T21:59:00
        type_when="$SHELL_PROMPT"
        type_text='desktop\ntimezone +15\ntimezone +09:00\ndate\nappearance mode time\n'
        expect=$(printf '%s\n' "$expect" "$(first_program_expect "$board")" \
            "${SHELL_PROMPT}desktop" "Desktop: the console is in a window, 66x32 characters" \
            "timezone: give UTC or an offset from -12:00 to +14:00, like +09:00" \
            "Time zone: +09:00" "${SHELL_PROMPT}date" "2026-12-23 06:59:" "+09:00" \
            "Appearance: mode time (dark now), accent blue, corners round, font sans, glass 80" \
            "Appearance: light now (by time of day)")
        screen_pixels="5,5=$(wall 1280 800 light 5 5) 1240,792=$(wall 1280 800 light 1240 792)
            640,40=$(glass 1280 800 light 640 40 edge) 150,50=$(glass 1280 800 light 150 50 fill)
            38,56=e5484d"
        timeout=$((timeout + 45))
        ;;
    windows)
        # pc only: the normal kernel with a USB tablet and keyboard. desktop, then about
        # opens the About window (at 840,80, 420x180) with the focus: a word typed then
        # must not reach the shell (no space in it: Space would open the dock's ask field). The tablet drags About by its title bar 140 left and
        # 320 down (to 700,400) and clicks the console's window, which takes the focus
        # back and comes on top: the next line reaches the shell. The screen dump must
        # show About at its new place (frame line, title bar, content) partly under the
        # console's window, and the desktop where About was. Tablet positions are
        # chosen so the kernel's scaling lands on exact pixels.
        type_when="$SHELL_PROMPT"
        pointer_steps="key:desktop%0a wait:2 key:about%0a wait:1 key:lost%0a wait:1
            abs:29206,3937 down:left abs:27500,10000 abs:25620,17061 up:left wait:1
            abs:2562,8203 click:left wait:1 key:echo%20focus%20back%0a"
        pc_extra="-device qemu-xhci,id=xhci -device usb-kbd,bus=xhci.0
              -device usb-tablet,bus=xhci.0"
        forbid="lost"
        expect=$(printf '%s\n' "$expect" "$(first_program_expect pc)" \
            "${SHELL_PROMPT}desktop" "Desktop: the console is in a window, 66x32 characters" \
            "${SHELL_PROMPT}about" "${SHELL_PROMPT}echo focus back" "focus back")
        screen_pixels="1000,405=$(glass 1280 800 light 1000 405 fill)
            1000,400=$(glass 1280 800 light 1000 400 edge) 1000,552=ffffff
            1000,150=$(wall 1280 800 light 1000 150)
            816,500=$CONSOLE_BG"
        timeout=$((timeout + 15))
        ;;
    appwin)
        # desktop, then WINDOW.BIN three times. Without -w it does not hold the windows
        # permission: the kernel asks in a permission request, and Escape denies it (exit
        # code 1, SYS_EPERM, and the refusal reported). With -w it opens a 360x140 window, draws
        # a blue bar and text, and ends; the kernel must close the window. With -w and a
        # long wait its window stays for the screen dump: the first program window is
        # centred, its top at 120 (frame 362x173, content 32 below its top), so a window
        # left open by the earlier run would push it 30 pixels down and to the right.
        # The dump must show its title bar, its bar, its white content, a set and an
        # unset pixel of the text's first glyph (H at 16,30, scale 2), three pixels of
        # its 8x8 chessboard picture at 300,30 and the white just past it, and the desktop.
        # Each command is typed once the one before has had time to finish: keys
        # typed all at once while a program runs can overflow the keyboard's queue
        # (seen on the CI's slower machine).
        type_when="$SHELL_PROMPT"
        pointer_steps="key:desktop%0a wait:2 key:run%20WINDOW.BIN%0a wait:2 key:%1b wait:2
            key:run%20-w%20WINDOW.BIN%0a wait:3 key:run%20-w%20WINDOW.BIN%20100000000%0a"
        sw=$SCREEN_W sh_=$SCREEN_H chars=66x30
        [ "$board" = pc ] && sw=1280 sh_=800 chars=66x32
        wx=$(((sw - 362) / 2)) cx=$(((sw - 362) / 2 + 1)) cy=152
        expect=$(printf '%s\n' "$expect" "$(first_program_expect "$board")" \
            "${SHELL_PROMPT}desktop" "Desktop: the console is in a window, $chars characters" \
            "${SHELL_PROMPT}run WINDOW.BIN" "(WINDOW.BIN) denied windows by the user" \
            "[WINDOW.BIN exited with code 1]" \
            "${SHELL_PROMPT}run -w WINDOW.BIN" "WINDOW.BIN: window open" \
            "[WINDOW.BIN exited with code 0]" "${SHELL_PROMPT}run -w WINDOW.BIN 100000000" \
            "WINDOW.BIN: waiting")
        screen_pixels="$((wx + 300)),125=$(glass $sw $sh_ light $((wx + 300)) 125 fill) $((cx + 100)),$((cy + 3))=2f5fa0
            $((cx + 300)),$((cy + 100))=ffffff $((cx + 16)),$((cy + 30))=1c1c24
            $((cx + 18)),$((cy + 30))=ffffff $((sw - 6)),400=$(wall $sw $sh_ light $((sw - 6)) 400)
            $((cx + 300)),$((cy + 30))=e5484d $((cx + 301)),$((cy + 30))=3fb06b
            $((cx + 300)),$((cy + 31))=3fb06b $((cx + 308)),$((cy + 30))=ffffff"
        timeout=$((timeout + 15))
        ;;
    permission)
        # pc only, with the tablet: WINDOW.BIN without the windows permission, three
        # times. The permission request (420x136 in the middle, at 430,332; Deny at
        # 570,414 and Allow once at 706,414, each 124x34) takes the keys typed while it
        # is open ("echo leak" must never reach the shell), and a click on Allow once
        # lets the program open its window until it ends. A click on Deny refuses it.
        # The third request stays open for the screen dump: the panel's glass, Allow
        # once on the accent colour, and no program window (its title bar would cover
        # the console's background at 640,125).
        type_when="$SHELL_PROMPT"
        pointer_steps="key:desktop%0a wait:2 key:run%20WINDOW.BIN%0a wait:2
            key:echo%20leak%0a wait:1 abs:18942,17612 click:left wait:3
            key:run%20WINDOW.BIN%20100000000%0a wait:2 abs:15359,17612 click:left wait:3
            key:run%20WINDOW.BIN%20100000000%0a wait:3"
        pc_extra="-device qemu-xhci,id=xhci -device usb-kbd,bus=xhci.0
              -device usb-tablet,bus=xhci.0"
        forbid="leak"
        expect=$(printf '%s\n' "$expect" "$(first_program_expect pc)" \
            "${SHELL_PROMPT}desktop" "Desktop: the console is in a window, 66x32 characters" \
            "(WINDOW.BIN) allowed windows by the user, until it ends" "WINDOW.BIN: window open" \
            "[WINDOW.BIN exited with code 0]" "(WINDOW.BIN) denied windows by the user" \
            "[WINDOW.BIN exited with code 1]" "${SHELL_PROMPT}run WINDOW.BIN 100000000")
        after_mark="${SHELL_PROMPT}run WINDOW.BIN 100000000"
        after_lines=$(printf '%s\n' "(WINDOW.BIN) denied windows by the user" \
            "[WINDOW.BIN exited with code 1]" "${SHELL_PROMPT}run WINDOW.BIN 100000000")
        screen_pixels="440,400=$(glass 1280 800 light 440 400 fill) 712,431=2f6fde
            712,445=2f6fde 640,125=$CONSOLE_BG"
        timeout=$((timeout + 25))
        ;;
    fonts)
        # fonts added from the disk: SANS.TTF (Wyrm Sans) is read by FONTRD.BIN with no
        # permissions and listed; adding it again and adding a text file are refused; a
        # sample needs the desktop. On the desktop, Appearance takes the added font for
        # window titles (refusing one not added) and gives it back for a family. The sample window (640x200 content,
        # centred, its top at 120) must show its title bar and white margin, and the
        # kernel's count of inked pixels must equal the host's drawing of the same sample
        # (tests/fonttext_test.c, the same library code on the same font).
        type_when="$SHELL_PROMPT"
        pointer_steps="key:fonts%20add%20SANS.TTF%0a wait:2 key:fonts%0a wait:1
            key:fonts%20add%20sans.ttf%0a wait:1 key:fonts%20add%20HELLO.TXT%0a wait:2
            key:fonts%20show%20SANS.TTF%0a wait:1 key:desktop%0a wait:2
            key:appearance%20font%20NOPE.TTF%0a wait:1 key:appearance%20font%20SANS.TTF%0a wait:2
            key:appearance%20font%20sans%0a wait:2 key:appearance%20font%20SANS.TTF%0a wait:2
            key:fonts%20show%20SANS.TTF%0a"
        sh tests/fonttext_test.sh > "$LOG_DIR/fonttext-$run.log" 2>&1
        inked=$(build/host/fonttext_test --sample build/disk-files/SANS.TTF SANS.TTF)
        sw=$SCREEN_W sh_=$SCREEN_H chars=66x30
        [ "$board" = pc ] && sw=1280 sh_=800 chars=66x32
        wx=$(((sw - 642) / 2)) cx=$(((sw - 642) / 2 + 1)) cy=152
        expect=$(printf '%s\n' "$expect" "$(first_program_expect "$board")" \
            "${SHELL_PROMPT}fonts add SANS.TTF" \
            "fonts: SANS.TTF added (read and checked by FONTRD.BIN, no permissions)" \
            "  SANS.TTF" "1 added fonts" "fonts: sans.ttf is already added" \
            "fonts: HELLO.TXT is not a font the reader can read" \
            "fonts: only on the desktop" \
            "Desktop: the console is in a window, $chars characters" \
            "appearance: unknown setting or value (try help)" \
            "Appearance: mode light, accent blue, corners round, font SANS.TTF (added), glass 80" \
            "Appearance: mode light, accent blue, corners round, font sans, glass 80" \
            "Appearance: mode light, accent blue, corners round, font SANS.TTF (added), glass 80" \
            "fonts: SANS.TTF sample shown, $inked pixels inked")
        screen_pixels="$((wx + 300)),125=$(glass $sw $sh_ light $((wx + 300)) 125 fill) $((cx + 4)),$((cy + 4))=ffffff
            $((cx + 630)),$((cy + 190))=ffffff
            $((sw - 6)),400=$(wall $sw $sh_ light $((sw - 6)) 400)"
        timeout=$((timeout + 20))
        ;;
    photo)
        # pc only: the test disk's PHOTO.PNG (tools/mkphoto.py, 320x200) covers the
        # 1280x800 screen at exactly four times its size, so away from the middle lines
        # each quarter is one colour: red, green, blue, and orange at half alpha over
        # black. The edges at 6 and 1274 are clear of the console's window, the bar and
        # the dock. A dark look must keep the photo (it is shown in both looks).
        type_when="$SHELL_PROMPT"
        pointer_steps="key:wallpaper%20PHOTO.PNG%0a wait:1 key:desktop%0a wait:2
            key:wallpaper%20NOPE.PNG%0a wait:1 key:wallpaper%20HELLO.TXT%0a wait:2
            key:wallpaper%20PHOTO.PNG%0a wait:3 key:wallpaper%20default%0a wait:3
            key:wallpaper%20PHOTO.PNG%0a wait:3 key:appearance%20mode%20dark%0a wait:3"
        expect=$(printf '%s\n' "$expect" "$(first_program_expect pc)" \
            "wallpaper: needs the desktop (try desktop)" \
            "Desktop: the console is in a window, 66x32 characters" \
            "wallpaper: cannot read NOPE.PNG" \
            "wallpaper: HELLO.TXT is not a PNG photo the reader can read" \
            "wallpaper: PHOTO.PNG, 1280x800 (read and scaled by PNGRD.BIN, no permissions)" \
            "wallpaper: the drawn wallpaper" \
            "Appearance: mode dark, accent blue, corners round, font sans, glass 80")
        after_mark="${SHELL_PROMPT}wallpaper default"
        after_lines=$(printf '%s\n' "wallpaper: the drawn wallpaper" \
            "wallpaper: PHOTO.PNG, 1280x800 (read and scaled by PNGRD.BIN, no permissions)")
        screen_pixels="6,300=d04040 1274,300=40c060 6,600=3050e0 1274,600=643219"
        timeout=$((timeout + 20))
        ;;
    scene)
        # pc only: stars 4, 5 and 9 of lib/wallpaper.c (centres 972,112, 1126,80 and
        # 1075,264 on a 1280x800 screen) are right of the console's window, below the bar.
        type_when="$SHELL_PROMPT"
        screen_settle=2
        type_text='desktop\nappearance mode dark\n'
        expect=$(printf '%s\n' "$expect" "$(first_program_expect pc)" \
            "Desktop: the console is in a window, 66x32 characters" \
            "Appearance: mode dark, accent blue, corners round, font sans, glass 80")
        screen_pixels="any:972,112!=$(wall 1280 800 dark 972 112);1126,80!=$(wall 1280 800 dark 1126 80);1075,264!=$(wall 1280 800 dark 1075 264)
            976,112=$(wall 1280 800 dark 976 112) 1126,84=$(wall 1280 800 dark 1126 84)
            1071,264=$(wall 1280 800 dark 1071 264) 1075,260=$(wall 1280 800 dark 1075 260)"
        timeout=$((timeout + 10))
        ;;
    aurora)
        # pc only: still (motion off), so the pixels are the host's drawing exactly.
        type_when="$SHELL_PROMPT"
        pointer_steps="key:desktop%0a wait:2 key:wallpaper%20aurora%0a wait:3
            key:appearance%20mode%20dark%20motion%20off%0a wait:3"
        expect=$(printf '%s\n' "$expect" "$(first_program_expect pc)" \
            "Desktop: the console is in a window, 66x32 characters" \
            "wallpaper: aurora, drawn by Wyrm OS (a day and a night look)" \
            "Appearance: mode dark, accent blue, corners round, font sans, glass 80, motion off")
        screen_pixels="1100,300=$(wall 1280 800 dark 1100 300 aurora)
            1180,330=$(wall 1280 800 dark 1180 330 aurora) 1270,120=$(wall 1280 800 dark 1270 120 aurora)
            1100,650=$(wall 1280 800 dark 1100 650 aurora) 1000,400=$(wall 1280 800 dark 1000 400 aurora)"
        timeout=$((timeout + 10))
        ;;
    sea)
        # pc only: still (motion off), so the pixels are the host's drawing exactly. The
        # sun is at 896,416; the horizon at row 480; its path of light below the sun.
        type_when="$SHELL_PROMPT"
        pointer_steps="key:desktop%0a wait:2 key:wallpaper%20sea%0a wait:3
            key:appearance%20mode%20light%20motion%20off%0a wait:3"
        expect=$(printf '%s\n' "$expect" "$(first_program_expect pc)" \
            "Desktop: the console is in a window, 66x32 characters" \
            "wallpaper: sea, drawn by Wyrm OS (a day and a night look)" \
            "Appearance: mode light, accent blue, corners round, font sans, glass 80, motion off")
        screen_pixels="900,650=$(wall 1280 800 light 900 650 sea)
            1100,600=$(wall 1280 800 light 1100 600 sea) 1200,200=$(wall 1280 800 light 1200 200 sea)
            896,416=$(wall 1280 800 light 896 416 sea) 1000,478=$(wall 1280 800 light 1000 478 sea)
            1000,482=$(wall 1280 800 light 1000 482 sea)"
        timeout=$((timeout + 10))
        ;;
    city)
        # pc only: still (motion off), so the pixels are the host's drawing exactly.
        # 1032,450 and 990,478 are lit windows; 1050,650 a dark one; 1000,600 a near
        # tower, 1200,450 a far one, 900,300 the sky.
        type_when="$SHELL_PROMPT"
        pointer_steps="key:desktop%0a wait:2 key:wallpaper%20city%0a wait:3
            key:appearance%20mode%20dark%20motion%20off%0a wait:3"
        expect=$(printf '%s\n' "$expect" "$(first_program_expect pc)" \
            "Desktop: the console is in a window, 66x32 characters" \
            "wallpaper: city, drawn by Wyrm OS (a day and a night look)" \
            "Appearance: mode dark, accent blue, corners round, font sans, glass 80, motion off")
        screen_pixels="1032,450=$(wall 1280 800 dark 1032 450 city)
            990,478=$(wall 1280 800 dark 990 478 city) 1050,650=$(wall 1280 800 dark 1050 650 city)
            1000,600=$(wall 1280 800 dark 1000 600 city) 1200,450=$(wall 1280 800 dark 1200 450 city)
            900,300=$(wall 1280 800 dark 900 300 city)"
        timeout=$((timeout + 10))
        ;;
    clouds)
        # pc only: rows 250, 320 and 390 thousandths of the height (200, 256 and 312),
        # x from 840 to 1270 every 20 pixels: the points tests/wallpaper_test.c checks.
        type_when="$SHELL_PROMPT"
        screen_settle=2
        type_text='desktop\n'
        expect=$(printf '%s\n' "$expect" "$(first_program_expect pc)" \
            "Desktop: the console is in a window, 66x32 characters")
        cloud_points=
        for y in 200 256 312; do
            x=840
            while [ $x -le 1270 ]; do
                cloud_points="$cloud_points;$x,$y!=$(wall 1280 800 light $x $y)"
                x=$((x + 20))
            done
        done
        screen_pixels="any:${cloud_points#;} 1000,150=$(wall 1280 800 light 1000 150)
            1100,360=$(wall 1280 800 light 1100 360) 1100,600=$(wall 1280 800 light 1100 600)"
        timeout=$((timeout + 10))
        ;;
    stillday)
        # pc only: the clouds run's points, two seconds after motion is turned off.
        type_when="$SHELL_PROMPT"
        pointer_steps="key:desktop%0a wait:3 key:appearance%20motion%20off%0a wait:2"
        expect=$(printf '%s\n' "$expect" "$(first_program_expect pc)" \
            "Desktop: the console is in a window, 66x32 characters" \
            "Appearance: mode light, accent blue, corners round, font sans, glass 80, motion off")
        screen_pixels=
        for y in 200 256 312; do
            x=840
            while [ $x -le 1270 ]; do
                screen_pixels="$screen_pixels $x,$y=$(wall 1280 800 light $x $y)"
                x=$((x + 20))
            done
        done
        timeout=$((timeout + 10))
        ;;
    still)
        # pc only: the stars of the scene run, two seconds after motion is turned off.
        type_when="$SHELL_PROMPT"
        pointer_steps="key:desktop%0a wait:2 key:appearance%20mode%20dark%0a wait:2
            key:appearance%20motion%20off%0a wait:2"
        expect=$(printf '%s\n' "$expect" "$(first_program_expect pc)" \
            "Desktop: the console is in a window, 66x32 characters" \
            "Appearance: mode dark, accent blue, corners round, font sans, glass 80, motion on" \
            "Appearance: mode dark, accent blue, corners round, font sans, glass 80, motion off")
        screen_pixels="972,112=$(wall 1280 800 dark 972 112) 1126,80=$(wall 1280 800 dark 1126 80)
            1075,264=$(wall 1280 800 dark 1075 264) 1126,81=$(wall 1280 800 dark 1126 81)
            973,112=$(wall 1280 800 dark 973 112)"
        timeout=$((timeout + 10))
        ;;
    appinput)
        # pc only: the normal kernel with a USB tablet and keyboard. desktop, then
        # WINDOW.BIN with -w and a long wait: its window (frame at 459,120, content at
        # 460,152) has the focus, so "hx" goes to it (it answers "key h" and "another
        # key") and must not reach the shell. A click at content 200,100 (screen
        # 660,252) is reported with those coordinates; a click on its close button
        # (screen 477,136) is reported too, and the program ends. The shell then has the
        # keyboard again: "echo keys  back" must answer. The screen dump must show the
        # console's window where the program's window was (the kernel closed it).
        type_when="$SHELL_PROMPT"
        pointer_steps="key:desktop%0a wait:2 key:run%20-w%20WINDOW.BIN%20100000000%0a wait:3
            key:hx wait:1 abs:16909,10335 click:left wait:1 abs:12221,5578 click:left wait:2
            key:echo%20keys%20%20back%0a"
        pc_extra="-device qemu-xhci,id=xhci -device usb-kbd,bus=xhci.0
              -device usb-tablet,bus=xhci.0"
        forbid="hxecho"
        expect=$(printf '%s\n' "$expect" "$(first_program_expect pc)" \
            "${SHELL_PROMPT}desktop" "Desktop: the console is in a window, 66x32 characters" \
            "${SHELL_PROMPT}run -w WINDOW.BIN 100000000" "WINDOW.BIN: waiting" \
            "WINDOW.BIN: key h" "WINDOW.BIN: another key" "WINDOW.BIN: click at 200,100" \
            "WINDOW.BIN: close clicked" "[WINDOW.BIN exited with code 0]" \
            "${SHELL_PROMPT}echo keys  back" "keys back")
        screen_pixels="760,252=$CONSOLE_BG 600,130=$CONSOLE_BG"
        timeout=$((timeout + 25))
        ;;
    terminal)
        # pc only: the normal kernel with a USB tablet and keyboard. desktop, then
        # terminal opens a Terminal window (frame at 490,60, 64x30 characters) with its
        # own shell and the focus: "echo one" is typed into it. A terminal opened from
        # that terminal (frame at 460,90) takes "echo two". "exit" closes the second
        # terminal, so the first has the keyboard again and runs SPIN.BIN, which spins
        # without calling the kernel; a click on the first terminal's close button
        # (508,76) stops the program (at a timer interrupt) and closes the terminal too.
        # A click in the console's window gives the keyboard back to the first shell:
        # "echo back" answers there, and exit is refused there. Two clicks on the top
        # bar's light/dark switch (1077,20) turn the desktop dark and light again. A third
        # terminal is closed from its menu (the name "Terminal" in the bar at 150,20, then
        # Close at 180,91), and the console's menu opens About (180,61): the screen must
        # show the wallpaper where the terminal was and About's window (840,80). A click
        # on the dock's Terminal (644,756) brings the console's window back to the top and
        # gives it the keyboard again (816,300, right of its 66
        # columns, is its background whatever it shows). After
        # an empty line (for a fresh prompt), log prints the kernel log from the boot's
        # first lines on (checked after its prompt line). Every shell writes to the serial
        # line too; the screen dump must show the wallpaper where both terminals were.
        type_when="$SHELL_PROMPT"
        pointer_steps="key:desktop%0a wait:2 key:terminal%0a wait:2 key:echo%20one%0a wait:1
            key:terminal%0a wait:2 key:echo%20two%0a wait:1 key:exit%0a wait:2
            key:run%20SPIN.BIN%0a wait:2 abs:13005,3113 click:left wait:2 abs:2562,8203
            click:left wait:1 key:echo%20back%0a wait:1 key:exit%0a wait:1
            abs:27572,820 click:left wait:4 abs:27572,820 click:left wait:4
            key:terminal%0a wait:2 abs:3840,820 click:left wait:1 abs:4608,3728 click:left
            wait:2 abs:3840,820 click:left wait:1 abs:4608,2499 click:left wait:2
            abs:16486,30965 click:left wait:1 key:%0a wait:1 key:log%0a"
        pc_extra="-device qemu-xhci,id=xhci -device usb-kbd,bus=xhci.0
              -device usb-tablet,bus=xhci.0"
        expect=$(printf '%s\n' "$expect" "$(first_program_expect pc)" \
            "${SHELL_PROMPT}desktop" "Desktop: the console is in a window, 66x32 characters" \
            "${SHELL_PROMPT}terminal" "Terminal: opened, with its own shell" \
            "Shell:  type help for the commands" "${SHELL_PROMPT}echo one" "one" \
            "${SHELL_PROMPT}terminal" "Terminal: opened, with its own shell" \
            "Shell:  type help for the commands" "${SHELL_PROMPT}echo two" "two" \
            "${SHELL_PROMPT}exit" "run SPIN.BIN" "SPIN.BIN: spinning" "[SPIN.BIN stopped]" \
            "${SHELL_PROMPT}echo back" "back" "${SHELL_PROMPT}exit" \
            "exit: only in a terminal (the console's shell keeps running)" \
            "${SHELL_PROMPT}log")
        # The log printed again after the log command: the boot's first lines and the
        # desktop's, up to the refused exit.
        after_mark="${SHELL_PROMPT}log"
        after_lines=$(printf '%s\n' "Board:  pc (x86_64, UEFI)" \
            "Desktop: the console is in a window, 66x32 characters" \
            "SPIN.BIN: spinning" "exit: only in a terminal (the console's shell keeps running)" \
            "Appearance: dark now (from the top bar)" "Appearance: light now (from the top bar)" \
            "Terminal: opened, with its own shell")
        screen_pixels="1000,72=$(wall 1280 800 light 1000 72)
            1240,600=$(wall 1280 800 light 1240 600) 950,100=$(glass 1280 800 light 950 100 fill)
            853,124=ffffff 816,300=$CONSOLE_BG"
        timeout=$((timeout + 35))
        ;;
    dock)
        # pc only, with a USB tablet and keyboard: on the desktop, a click on the dock's
        # Terminal (644,756) while the console's window has the focus opens a new terminal
        # (the look thread says so), which gets the keyboard: "echo dock" answers in it.
        # A click on the ask field (460,756) opens it and takes the keyboard; a click on
        # the terminal (700,400) closes it and forgets the "x" typed; opened again,
        # "files" and Enter open the first result, the Files app (not written yet: the log
        # says so; "xfiles" would find nothing), and close it, so the terminal has the
        # keyboard again: icons opens the Icons window, and with it focused Space opens
        # the field: "hello.t" and Enter open HELLO.TXT in a new terminal, which shows it.
        # Opened with a click, "term" shows one result, the Terminal (row at 378,674), and
        # a click on it opens a terminal. Last, "hello.b" stays in the open field. The
        # screen must show the new terminals' background, the dock's glass, the open
        # field's accent ring, its two results in a glass panel (HELLO.BIN first, marked
        # in the accent colour at 630,657, then CHELLO.BIN on the glass) and the mark
        # under the Terminal.
        type_when="$SHELL_PROMPT"
        pointer_steps="key:desktop%0a wait:2 abs:16486,30965 click:left wait:3
            key:echo%20dock%0a wait:2 abs:11776,30965 click:left wait:1 key:x wait:1
            abs:17920,16384 click:left wait:1 abs:11776,30965 click:left wait:1 key:files%0a
            wait:2 key:icons%0a wait:2 key:%20 wait:1 key:hello.t%0a wait:3
            abs:11776,30965 click:left wait:1 key:term wait:1 abs:12800,28262 click:left
            wait:3 abs:11776,30965 click:left wait:1 key:hello.b wait:2"
        pc_extra="-device qemu-xhci,id=xhci -device usb-kbd,bus=xhci.0
              -device usb-tablet,bus=xhci.0"
        expect=$(printf '%s\n' "$expect" "$(first_program_expect pc)" \
            "${SHELL_PROMPT}desktop" "Desktop: the console is in a window, 66x32 characters" \
            "Terminal: opened from the dock" "Shell:  type help for the commands" \
            "${SHELL_PROMPT}echo dock" "dock" "Ask or search: files" \
            "Ask or search: Files is not ready yet" "Ask or search: hello.t" \
            "Ask or search: HELLO.TXT opened in a terminal" \
            "Hello from the Wyrm OS test disk!" "Ask or search: term" \
            "Terminal: opened from the search")
        screen_pixels="1000,500=$CONSOLE_BG 816,600=$CONSOLE_BG
            366,758=$(glass 1280 800 light 366 758 fill) 460,740=2f6fde 460,741=2f6fde
            644,787=1c1c24 630,657=2f6fde 630,691=$(glass 1280 800 light 630 691 fill)
            1270,600=$(wall 1280 800 light 1270 600)"
        timeout=$((timeout + 30))
        ;;
    dockset)
        # pc only: dock before the desktop is refused; on it, dock shows the place, size,
        # hiding and apps, a place or size not offered is refused, and "position left
        # size 64" moves the dock to the left with 64-pixel icons: 88 wide, 468 tall,
        # centred below the top bar (at 6,186). Then its apps change: notes removed, the
        # terminal moved to the first place, notes added at the end; adding it again, an
        # app not known and a place not there are refused; hiding goes on and off. A
        # click on the Terminal, now first (52,230), opens a terminal (the console's
        # window has the focus). The
        # screen must show the dock's glass (50,268, between the first two icons), the
        # Terminal's icon first (20,198; checked at 40,250, away from the pointer) with
        # its mark between it and the edge (13,230),
        # Files' icon second (20,274) with no mark (13,306 is glass), the wallpaper where
        # the dock was at the bottom, and the console's window moved right of the dock
        # (from 20 to 100): 896,600, right of its 66 columns, is its background, and
        # 98,400, between it and the dock, the wallpaper.
        type_when="$SHELL_PROMPT"
        pointer_steps="key:dock%0a wait:1 key:desktop%0a wait:2 key:dock%0a wait:1
            key:dock%20position%20up%0a wait:1 key:dock%20size%2050%0a wait:1
            key:dock%20position%20left%20size%2064%0a wait:1 key:dock%20remove%20notes%0a
            wait:1 key:dock%20move%20terminal%201%0a wait:1 key:dock%20add%20notes%0a
            wait:1 key:dock%20add%20notes%0a wait:1 key:dock%20remove%20zzz%0a wait:1
            key:dock%20move%20files%209%0a wait:1 key:dock%20hide%20on%0a wait:1
            key:dock%20hide%20off%0a wait:1 abs:1331,9420 click:left wait:3"
        pc_extra="-device qemu-xhci,id=xhci -device usb-kbd,bus=xhci.0
              -device usb-tablet,bus=xhci.0"
        expect=$(printf '%s\n' "$expect" "$(first_program_expect pc)" \
            "${SHELL_PROMPT}dock" "dock: only on the desktop (type desktop)" \
            "${SHELL_PROMPT}desktop" "Desktop: the console is in a window, 66x32 characters" \
            "Dock: bottom, icons 48 pixels, always shown; apps: files terminal text notes ask settings" \
            "${SHELL_PROMPT}dock position up" \
            "dock: unknown setting or value (try help)" "${SHELL_PROMPT}dock size 50" \
            "${SHELL_PROMPT}dock position left size 64" "Dock: left, icons 64 pixels" \
            "apps: files terminal text ask settings" "apps: terminal files text ask settings" \
            "apps: terminal files text ask settings notes" "dock: notes is already in the dock" \
            "dock: give a place from 1 to 6" \
            "Dock: left, icons 64 pixels, hidden until the pointer reaches it; apps: terminal" \
            "${SHELL_PROMPT}dock hide off" "Terminal: opened from the dock")
        # Each refusal on its own, in order after its line.
        after_mark="${SHELL_PROMPT}dock size 50"
        after_lines=$(printf '%s\n' "dock: unknown setting or value (try help)" \
            "${SHELL_PROMPT}dock position left size 64" "Dock: left, icons 64 pixels" \
            "${SHELL_PROMPT}dock add notes" "${SHELL_PROMPT}dock add notes" \
            "dock: notes is already in the dock" "${SHELL_PROMPT}dock remove zzz" \
            "dock: unknown setting or value (try help)" "${SHELL_PROMPT}dock move files 9" \
            "dock: give a place from 1 to 6" "${SHELL_PROMPT}dock hide off" \
            "Dock: left, icons 64 pixels, always shown; apps: terminal files text ask settings notes")
        screen_pixels="50,268=$(glass 1280 800 light 50 268 fill)
            40,250=$(icon 1 64 20 52 000000) 13,230=1c1c24
            52,306=$(icon 0 64 32 32 000000) 13,306=$(glass 1280 800 light 13 306 fill)
            640,780=$(wall 1280 800 light 640 780) 896,600=$CONSOLE_BG
            98,400=$(wall 1280 800 light 98 400)"
        timeout=$((timeout + 25))
        ;;
    settings | badsettings)
        # virt only: the test disk copied, with a SETTINGS.TXT of the run's own, put on
        # it by the kernel's FAT32 code on the host (tests/fatfile.c).
        virt_disk="$LOG_DIR/disk-$run.img"
        cp "$build_dir/disk.img" "$virt_disk"
        start="wyrm-settings 1
mode dark
accent green
corners square
font serif
glass 30
motion off
wallpaper aurora
zone 540
dock-position left
dock-size 64
dock-hide off
dock-apps terminal notes"
        if [ "$variant" = settings ]; then
            printf '%s\n' "$start" > "$LOG_DIR/settings-$run.txt"
            settings_after="$LOG_DIR/settings-after-$run.txt"
            printf '%s\n' "$start" | sed 's/^accent green$/accent pink/; s/^zone 540$/zone -300/;
                s/^wallpaper aurora$/wallpaper hills/;
                s/^dock-position left$/dock-position right/; s/^dock-size 64$/dock-size 40/;
                s/^dock-apps terminal notes$/dock-apps terminal notes files/' > "$settings_after"
        else
            # One value not offered: the whole file refused.
            printf '%s\n' "$start" | sed 's/^glass 30$/glass 300/' > "$LOG_DIR/settings-$run.txt"
            settings_after="$LOG_DIR/settings-$run.txt"
        fi
        build/host/fatfile "$virt_disk" put SETTINGS.TXT "$LOG_DIR/settings-$run.txt" ||
            echo "fatfile: SETTINGS.TXT not put" >> "$LOG_DIR/fatfile-$run.log"
        type_when="$SHELL_PROMPT"
        if [ "$variant" = settings ]; then
            pointer_steps="key:timezone%0a wait:1 key:desktop%0a wait:2 key:dock%0a wait:1
                key:appearance%0a wait:1 key:appearance%20accent%20pink%0a wait:2
                key:dock%20position%20right%20size%2040%0a wait:2 key:dock%20add%20files%0a
                wait:2 key:timezone%20-05:00%0a wait:2 key:wallpaper%20hills%0a wait:3
                key:echo%20done%0a"
            expect=$(printf '%s\n' "$expect" "$(first_program_expect "$board")" \
                "Settings: read from SETTINGS.TXT" "${SHELL_PROMPT}timezone" "Time zone: +09:00" \
                "Desktop: the console is in a window" "Settings: wallpaper aurora" \
                "wallpaper: aurora, drawn by Wyrm OS (a day and a night look)" \
                "Dock: left, icons 64 pixels, always shown; apps: terminal notes" \
                "Appearance: mode dark, accent green, corners square, font serif, glass 30" \
                "Appearance: mode dark, accent pink, corners square, font serif, glass 30" \
                "Dock: right, icons 40 pixels, always shown; apps: terminal notes" \
                "Dock: right, icons 40 pixels, always shown; apps: terminal notes files" \
                "Time zone: -05:00" "wallpaper: hills, drawn by Wyrm OS (a day and a night look)" \
                "${SHELL_PROMPT}echo done" "done")
            forbid="Settings: could not be written to the disk"
        else
            pointer_steps="key:timezone%0a wait:1 key:desktop%0a wait:2 key:dock%0a wait:1
                key:appearance%0a wait:1 key:echo%20done%0a"
            expect=$(printf '%s\n' "$expect" "$(first_program_expect "$board")" \
                "Settings: SETTINGS.TXT refused (damaged or changed by hand), the defaults" \
                "${SHELL_PROMPT}timezone" "Time zone: UTC" \
                "Dock: bottom, icons 48 pixels, always shown; apps: files terminal text notes ask settings" \
                "Appearance: mode light, accent blue, corners round, font sans, glass 80" \
                "${SHELL_PROMPT}echo done" "done")
        fi
        timeout=$((timeout + 25))
        ;;
    poweroff)
        # pc only: poweroff at the shell must switch the machine off through ACPI (the
        # FADT's PM1 control block and the DSDT's \_S5): QEMU then exits by itself.
        type_when="$SHELL_PROMPT"
        type_text='poweroff\n'
        must_exit=1
        expect=$(printf '%s\n' "$expect" \
            "Power:  off by PM1 control at port 0x604 (S5 type 0/0); restart by the reset register (port 0xcf9, value 0xf)" \
            "${SHELL_PROMPT}poweroff" "Switching off")
        ;;
    reboot)
        # pc only: reboot at the shell must restart through the FADT's reset register,
        # without the fallbacks: the machine boots a second time.
        type_when="$SHELL_PROMPT"
        type_text='reboot\n'
        forbid="Restart: trying"
        expect=$(printf '%s\n' "$expect" "${SHELL_PROMPT}reboot" "Restarting")
        boots=2
        ;;
    e1000 | e1000-82545em | e1000e)
        # pc only: the network self-test with an Intel card as VMware and VirtualBox
        # give (QEMU's e1000 is the 82540EM as on VirtualBox, e1000-82545em VMware's
        # e1000, e1000e the 82574L as on VMware and QEMU), on QEMU's user
        # network: found with QEMU's default address and its link up, then the network
        # self-test as in the net run below.
        make_args="$make_args KERNEL_TEST=net"
        build_dir="build/$board-test-net"
        forbid="FAILED"
        timeout=$((timeout + 10)) # DHCP at boot (up to 4 s) and the pings
        dns_port=53535 # the self-test's names (tests/dns_server.py), at 10.0.2.2
        tcp_port=7777  # the self-test's TCP echo (tests/tcp_echo_server.py), at 10.0.2.2
        pc_extra="-netdev user,id=n0 -device $variant,netdev=n0,addr=02.0"
        if [ "$variant" = e1000 ]; then
            model=82540EM pci_id=8086:100e
        elif [ "$variant" = e1000-82545em ]; then
            model=82545EM pci_id=8086:100f
        else
            model=82574L pci_id=8086:10d3
        fi
        expect=$(printf '%s\n' "$expect" \
            "Net:    e1000 ($model) at 00:02.0, address 52:54:00:12:34:56, link up" \
            "PCI:    00:02.0 $pci_id network, driver e1000" \
            "Self-test: net wrong sizes refused, no ping without an address, mask with a hole refused" \
            "Net:    address 10.0.2.15/24 from DHCP server 10.0.2.2, lease 86400 s" \
            "Net:    gateway 10.0.2.2, DNS 10.0.2.3" \
            "Self-test: net DHCP gave 10.0.2.15/24, gateway 10.0.2.2, DNS 10.0.2.3" \
            "Self-test: net ping 10.0.2.2: reply in " \
            "ms, gateway at 52:55:0a:00:02:02" \
            "Self-test: net ping 10.0.2.99: no ARP answer (" \
            "Self-test: net DNS wyrm-test.example is 192.0.2.44, alias.wyrm-test.example is 192.0.2.44, missing.wyrm-test.example: no such name, bad..name: not a host name" \
            "Self-test: net TCP echo of 3000 bytes from 10.0.2.2:7777 (MSS 1460): done, closed: yes, port 7778: refused" \
            "perm: thread 2 (NETTEST.BIN) denied network" \
            "Self-test: net programs: lookups and a TCP echo 0, without the permission 0, a connection left open 0, then again 0")
        ;;
    usbnet)
        # pc only: the network self-test (as in the e1000 runs) with QEMU's USB
        # Ethernet adapter (usb-net, CDC ECM) on an xHCI controller as the only card:
        # found in its CDC ECM configuration with the address from its MAC string, then
        # every frame goes over USB bulk transfers.
        make_args="$make_args KERNEL_TEST=net"
        build_dir="build/$board-test-net"
        forbid="FAILED"
        timeout=$((timeout + 15)) # DHCP at boot (up to 4 s) and the pings
        dns_port=53535
        tcp_port=7777
        pc_extra="-netdev user,id=n0 -device qemu-xhci,id=xhci
              -device usb-net,bus=xhci.0,netdev=n0"
        expect=$(printf '%s\n' "$expect" \
            "USB:    xHCI 1.0 at 00:02.0, 8 ports, 64 slots; 1 of 1 devices set up" \
            "USB:    port 5, full speed: 0525:a4a2, USB 2.00, class 02/00/00, Ethernet" \
            "Net:    USB Ethernet (CDC ECM) on port 5, address 52:54:00:12:34:56, frames up to 1514 bytes" \
            "PCI:    00:02.0 1b36:000d USB, driver xhci" \
            "Self-test: net wrong sizes refused, no ping without an address, mask with a hole refused" \
            "Net:    address 10.0.2.15/24 from DHCP server 10.0.2.2, lease 86400 s" \
            "Net:    gateway 10.0.2.2, DNS 10.0.2.3" \
            "Self-test: net DHCP gave 10.0.2.15/24, gateway 10.0.2.2, DNS 10.0.2.3" \
            "Self-test: net ping 10.0.2.2: reply in " \
            "ms, gateway at 52:55:0a:00:02:02" \
            "Self-test: net ping 10.0.2.99: no ARP answer (" \
            "Self-test: net DNS wyrm-test.example is 192.0.2.44, alias.wyrm-test.example is 192.0.2.44, missing.wyrm-test.example: no such name, bad..name: not a host name" \
            "Self-test: net TCP echo of 3000 bytes from 10.0.2.2:7777 (MSS 1460): done, closed: yes, port 7778: refused" \
            "perm: thread 2 (NETTEST.BIN) denied network" \
            "Self-test: net programs: lookups and a TCP echo 0, without the permission 0, a connection left open 0, then again 0")
        ;;
    netshell)
        # The normal kernel with a virtio network card on QEMU's user network (MMIO on
        # virt, PCI on pc), and the shell's network commands: ip shows the card and the
        # address, gateway and DNS server from DHCP; ping reaches the gateway twice, gets
        # no ARP answer at an unused address, refuses a malformed host without asking
        # anyone, and refuses a count over 20.
        type_when="$SHELL_PROMPT"
        type_text='ip\nping 10.0.2.2 2\nping 10.0.2.99 1\nping bad..name\nping 10.0.2.2 21\n'
        timeout=$((timeout + 20)) # DHCP at boot, the typing and the pings
        if [ "$board" = pc ]; then
            pc_extra="-netdev user,id=n0 -device virtio-net-pci,netdev=n0,addr=02.0"
        else
            virt_extra="-netdev user,id=n0 -device virtio-net-device,netdev=n0"
            expect=$(printf '%s\n' "$expect" | sed 's/virtio: 32 slots, 2 in use/virtio: 32 slots, 3 in use/')
        fi
        expect=$(printf '%s\n' "$expect" "$(first_program_expect "$board")" \
            "${SHELL_PROMPT}ip" "virtio-net 52:54:00:12:34:56" \
            "  address 10.0.2.15/24, lease 86400 s" "  gateway 10.0.2.2, DNS 10.0.2.3" \
            " frames read, " \
            "reply from 10.0.2.2: seq 1, " "reply from 10.0.2.2: seq 2, " \
            "ping: 2 sent, 2 replies" \
            "seq 1: no ARP answer" "ping: 1 sent, 0 replies" \
            "ping: bad..name: not an address or a host name" \
            "ping: give a count from 1 to 20")
        ;;
    nodhcp)
        # virt only, the normal kernel with a virtio network card on a network where
        # nobody answers (a QEMU hub with nothing else on it): asking for an address
        # gets no offer, which is reported, and the boot goes on to the first program.
        # The kernel waits 4 s for an offer (NET_DHCP_WAIT_MS), so the run gets 10 s more.
        virt_extra="-netdev hubport,id=n0,hubid=0 -device virtio-net-device,netdev=n0"
        timeout=$((timeout + 10))
        expect=$(printf '%s\n' "$expect" | sed 's/virtio: 32 slots, 2 in use/virtio: 32 slots, 3 in use/')
        expect=$(printf '%s\n' "$expect" "Net:    no address on virtio-net (DHCP: no offer)" \
            "$(first_program_expect virt)") # last: the boot went on
        ;;
    net)
        # A virtio network card on QEMU's user network (the guest 10.0.2.15, the gateway
        # 10.0.2.2 at 52:55:0a:00:02:02), over MMIO on virt and over PCI on pc: the card
        # is found with QEMU's default address and its link up; frames of a wrong size
        # are refused; the IPv4 stack pings nothing without an address and refuses a
        # mask with a hole; at boot it gets QEMU's address, gateway and DNS server from
        # QEMU's DHCP server, finds the gateway with ARP and pings it, and gets no ARP
        # answer for an unused address (10.0.2.99); looks up names at tests/dns_server.py,
        # and sends 3000 bytes over TCP to tests/tcp_echo_server.py, reads them back and
        # closes, then is refused at the port after it, where nothing listens; then
        # NETTEST.BIN (user/c/nettest.c) uses the network system calls with the network
        # permission, is refused without it, and a connection it leaves open is reset.
        make_args="$make_args KERNEL_TEST=net"
        build_dir="build/$board-test-net"
        forbid="FAILED"
        timeout=$((timeout + 10)) # DHCP at boot (up to 4 s) and the pings
        dns_port=53535 # the self-test's names (tests/dns_server.py), at 10.0.2.2
        tcp_port=7777  # the self-test's TCP echo (tests/tcp_echo_server.py), at 10.0.2.2
        if [ "$board" = pc ]; then
            pc_extra="-netdev user,id=n0 -device virtio-net-pci,netdev=n0,addr=02.0"
            expect=$(printf '%s\n' "$expect" "Net:    virtio-net at 00:02.0, address" \
                "PCI:    00:02.0 1af4:1000 network, driver virtio-net")
        else
            virt_extra="-netdev user,id=n0 -device virtio-net-device,netdev=n0"
            # the card is the third virtio device in use
            expect=$(printf '%s\n' "$expect" | sed 's/virtio: 32 slots, 2 in use/virtio: 32 slots, 3 in use/')
            expect=$(printf '%s\n' "$expect" "Net:    virtio-net at 0x")
        fi
        expect=$(printf '%s\n' "$expect" \
            "address 52:54:00:12:34:56, link up" \
            "Self-test: net wrong sizes refused, no ping without an address, mask with a hole refused" \
            "Net:    address 10.0.2.15/24 from DHCP server 10.0.2.2, lease 86400 s" \
            "Net:    gateway 10.0.2.2, DNS 10.0.2.3" \
            "Self-test: net DHCP gave 10.0.2.15/24, gateway 10.0.2.2, DNS 10.0.2.3" \
            "Self-test: net ping 10.0.2.2: reply in " \
            "ms, gateway at 52:55:0a:00:02:02" \
            "Self-test: net ping 10.0.2.99: no ARP answer (" \
            "Self-test: net DNS wyrm-test.example is 192.0.2.44, alias.wyrm-test.example is 192.0.2.44, missing.wyrm-test.example: no such name, bad..name: not a host name" \
            "Self-test: net TCP echo of 3000 bytes from 10.0.2.2:7777 (MSS 1460): done, closed: yes, port 7778: refused" \
            "perm: thread 2 (NETTEST.BIN) denied network" \
            "Self-test: net programs: lookups and a TCP echo 0, without the permission 0, a connection left open 0, then again 0")
        ;;
    keyburst)
        # virt only, with the virtio keyboard: the kernel says it is ready, then stays
        # busy for 6 s with interrupts off (as while the desktop draws) while a word and
        # Enter are typed at once (about four events a key). Every key must have waited
        # in the device's buffers and be there the moment interrupts are back (with 8
        # buffers, as before, the device dropped all but 2 keys).
        type_when="Self-test: keyboard ready"
        pointer_steps="burst:wyrm7%0a"
        make_args="$make_args KERNEL_TEST=keyburst"
        build_dir="build/$board-test-keyburst"
        expect=$(printf '%s\n' "$expect" "Self-test: keyboard ready" \
            "Self-test: keyboard got \"wyrm7\" (0 dropped, 6 waited)")
        timeout=$((timeout + 6))
        ;;
    keyboard)
        type_when="Self-test: keyboard ready"
        type_text="$KEYS_TEXT\n"
        make_args="$make_args KERNEL_TEST=keyboard"
        build_dir="build/$board-test-keyboard"
        expect=$(printf '%s\n' "$expect" "Self-test: keyboard ready" \
            "Self-test: keyboard got \"$KEYS_TEXT\" (0 dropped)")
        ;;
    disk)
        make_args="$make_args KERNEL_TEST=disk"
        build_dir="build/$board-test-disk"
        if [ "$board" = pc ]; then
            # Read-only AHCI: reads checked, bad requests and writes refused, files whole.
            expect=$(printf '%s\n' "$expect" \
                "Self-test: AHCI reads OK, bad requests and writes refused" \
                "Self-test: read $(disk_file HELLO.TXT) from ahci1" \
                "Self-test: read $(disk_file NOTES.TXT) from ahci1" "Self-test: AHCI disk OK" \
                "$HELLO_BIN_LINE" "(hello.bin) denied console" \
                "Self-test: exec OK (HELLO.BIN loaded from ahci1 ran twice, exit code 42)")
        else
        expect=$(printf '%s\n' "$expect" "Self-test: disk OK" \
            "Self-test: FAT32 OK (volume \"WYRMOS TEST\", $(disk_file HELLO.TXT), $(disk_file NOTES.TXT))" \
            "$HELLO_BIN_LINE" "(hello.bin) denied console" \
            "Self-test: exec OK (HELLO.BIN loaded from $(board_disk "$board") ran twice, exit code 42)")
        fi
        # The SD card is slow in QEMU: on the CI's slower machine rpi4-disk ran past 10 s
        # twice while it loaded HELLO.BIN (only the waiting time changes).
        timeout=$((timeout + 10))
        ;;
    heap)
        make_args="$make_args KERNEL_TEST=heap"
        build_dir="build/$board-test-heap"
        expect=$(printf '%s\n' "$expect" "Self-test: heap OK" "freed memory wiped)")
        ;;
    pmm)
        make_args="$make_args KERNEL_TEST=pmm"
        build_dir="build/$board-test-pmm"
        expect=$(printf '%s\n' "$expect" "Self-test: page allocator OK")
        ;;
    *)
        echo "  FAIL    boot $run: unknown variant '$variant'"
        status=1
        continue
        ;;
    esac

    # Raw images: QEMU follows the arm64 boot protocol and passes the Device Tree in x0.
    case "$board" in
    virt)
        if [ -n "$virt_pci_direct" ]; then
            # virt-pci, virt-nvme: no firmware, only PCI devices ($virt_pci_direct).
            qemu_args="-M virt$machine_opts -cpu cortex-a72 -m 1G -nic none -kernel $build_dir/kernel8.img
              -drive if=none,format=raw,file=$build_dir/disk.img,id=disk0
              $virt_pci_direct -device ramfb"
        elif [ -n "$virt_image_only" ]; then
            # virt-uefiboot, virt-uefihvf: the disk image as the only disk.
            qemu_args="-M virt$machine_opts $virt_cpu -m 1G -nic none
              -drive if=pflash,format=raw,readonly=on,file=$UEFI_FW_AA64
              -drive if=none,format=raw,file=$uefi_drive,id=boot
              -device virtio-blk-pci,drive=boot,addr=0x1,disable-legacy=on,bootindex=0
              -device virtio-keyboard-pci,addr=0x2 -device virtio-rng-pci,addr=0x3
              -device ramfb"
        elif [ -n "$virt_sata" ]; then
            # virt-uefisata: the disk image on SATA, the loader from the ESP folder.
            qemu_args="-M virt$machine_opts $virt_cpu -m 1G -nic none
              -drive if=pflash,format=raw,readonly=on,file=$UEFI_FW_AA64
              -drive if=none,format=raw,file=$uefi_drive,id=boot
              -device ich9-ahci,id=ahci,addr=0x1 -device ide-hd,drive=boot,bus=ahci.0
              -drive if=none,format=raw,file=fat:rw:$uefi_esp,id=esp
              -device virtio-blk-pci,drive=esp,addr=0x4,bootindex=0
              -device qemu-xhci,addr=0x2 -device usb-kbd -device usb-tablet
              -device virtio-rng-pci,addr=0x3 -device ramfb"
        elif [ -n "$virt_pci_only" ]; then
            # virt-uefipci: the ESP folder, the test disk and the keyboard over PCI.
            qemu_args="-M virt$machine_opts $virt_cpu -m 1G -nic none
              -drive if=pflash,format=raw,readonly=on,file=$UEFI_FW_AA64
              -drive if=none,format=raw,file=${uefi_drive:-fat:rw:$uefi_esp},id=esp
              -device virtio-blk-pci,drive=esp,addr=0x4,bootindex=0
              -drive if=none,format=raw,file=build/virt/disk.img,id=disk0
              -device virtio-blk-pci,drive=disk0,addr=0x1,disable-legacy=on
              -device virtio-keyboard-pci,addr=0x2 -device ramfb $virt_pci_net"
        elif [ -n "$uefi_aa64" ]; then
            # The kernel's devices too, as the plain virt run (uefidt starts the kernel).
            qemu_args="-M virt$machine_opts -cpu cortex-a72 -m 1G -nic none
              -drive if=pflash,format=raw,readonly=on,file=$UEFI_FW_AA64
              -drive format=raw,file=${uefi_drive:-fat:rw:$uefi_esp}
              -global virtio-mmio.force-legacy=false
              -drive if=none,format=raw,file=build/virt/disk.img,id=disk0
              -device virtio-blk-device,drive=disk0 -device ramfb
              -device virtio-keyboard-device $virt_extra"
        else
            qemu_args="-M virt$machine_opts -cpu cortex-a72 -m 1G -nic none -kernel $build_dir/kernel8.img
              -global virtio-mmio.force-legacy=false
              -drive if=none,format=raw,file=${virt_disk:-$build_dir/disk.img},id=disk0
              -device virtio-blk-device,drive=disk0 -device ramfb
              -device virtio-keyboard-device $virt_extra"
        fi ;;
    rpi4) qemu_args="-M raspi4b$machine_opts -kernel $build_dir/kernel8.img -dtb $build_dir/qemu.dtb
              -drive if=sd,format=raw,file=$build_dir/disk.img" ;;
    pc)
        # OVMF boots the loader from the EFI system partition folder (board/pc/pc.mk), or
        # from the disk image.
        qemu_cmd=$QEMU_X86
        pc_boot=${pc_boot:-fat:rw:$build_dir/esp}
        qemu_args="-M q35$machine_opts -cpu $pc_cpu -m 1G -nic none $pc_firmware
              -drive format=$pc_boot_fmt,file=$pc_boot
              -drive if=none,format=raw,file=$build_dir/disk.img,id=disk1
              -device ide-hd,drive=disk1,bus=ide.1 $pc_extra" ;;
    *)
        echo "  FAIL    boot $run: unknown board '$board'"
        status=1
        continue
        ;;
    esac
    # The wall clock's starting time, where the run checks it.
    [ -n "$rtc_base" ] && qemu_args="$qemu_args -rtc base=$rtc_base"

    log="$LOG_DIR/boot-$run.log"
    : > "$log"

    # shellcheck disable=SC2086 # make_args holds several words on purpose
    if ! $MAKE -s $make_args > "$LOG_DIR/build-$run.log" 2>&1; then
        echo "  FAIL    boot $run: build failed (see $LOG_DIR/build-$run.log)"
        status=1
        continue
    fi
    if [ -n "$refused" ]; then
        rm -rf "$refused"
        if [ -n "$uefi_aa64" ]; then
            cp -R "build/virt/uefi/esp" "$refused"
        else
            cp -R "$build_dir/esp" "$refused"
        fi
        case "$variant" in
        badsig | uefibad)
            # One bit in the middle of the code: the file still parses as an ELF, so
            # only the signature check can catch it.
            $PYTHON -c 'import sys; f = open(sys.argv[1], "r+b"); n = f.seek(0, 2) // 2
f.seek(n); b = f.read(1); f.seek(n); f.write(bytes([b[0] ^ 1]))' "$refused/WYRM/KERNEL.ELF" ;;
        nosig) rm "$refused/WYRM/KERNEL.SIG" ;;
        otherkey)
            rm -f "$LOG_DIR/other.pub" "$LOG_DIR/other.key" "$refused/WYRM/KERNEL.SIG"
            build/host/slhsign keygen "$LOG_DIR/other.pub" "$LOG_DIR/other.key" &&
                build/host/slhsign sign "$LOG_DIR/other.key" "$refused/WYRM/KERNEL.ELF" \
                    "$refused/WYRM/KERNEL.SIG" ;;
        esac
    fi
    if [ "$variant" = shell ]; then
        expect=$(printf '%s\n' "$expect" \
            "$(printf '%8s  HELLO.BIN' "$(wc -c < "$build_dir/user/HELLO.BIN" | tr -d ' ')")" \
            "$(printf '%8s  CHELLO.BIN' "$(wc -c < "$build_dir/user/CHELLO.BIN" | tr -d ' ')")" \
            "$(printf '%8s  SANS.TTF' "$(wc -c < build/disk-files/SANS.TTF | tr -d ' ')")" \
            "$(printf '%8s  FONTRD.BIN' "$(wc -c < "$build_dir/user/FONTRD.BIN" | tr -d ' ')")" \
            "$(printf '%8s  IOTEST.BIN' "$(wc -c < "$build_dir/user/IOTEST.BIN" | tr -d ' ')")" \
            "$(printf '%8s  WINDOW.BIN' "$(wc -c < "$build_dir/user/WINDOW.BIN" | tr -d ' ')")" \
            "$(printf '%8s  SPIN.BIN' "$(wc -c < "$build_dir/user/SPIN.BIN" | tr -d ' ')")" \
            "$(printf '%8s  PNGRD.BIN' "$(wc -c < "$build_dir/user/PNGRD.BIN" | tr -d ' ')")" \
            "$(printf '%8s  NETTEST.BIN' "$(wc -c < "$build_dir/user/NETTEST.BIN" | tr -d ' ')")" \
            "$(printf '%8s  PHOTO.PNG' "$(wc -c < build/disk-files/PHOTO.PNG | tr -d ' ')")" \
            "bogus: unknown command or wrong arguments (try help)")
    fi

    # shellcheck disable=SC2086 # qemu_args holds several words on purpose
    # QMP socket for screen dumps; a short relative path (Unix socket paths are limited).
    qmp="$LOG_DIR/qmp-$run.sock"
    rm -f "$qmp"
    # pc: the AHCI driver is read-only, so the test disk must come back unchanged.
    disk_sum=
    [ "$board" = pc ] && [ -f "$build_dir/disk.img" ] && disk_sum=$(cksum < "$build_dir/disk.img")
    image_sum=
    case "$variant" in image | vhd) image_sum=$(cksum < "$pc_boot") ;; esac
    [ -n "$uefi_drive" ] && image_sum=$(cksum < "$uefi_drive")
    nvme_sum=
    stick_sum=
    if [ "$variant" = usbstick ]; then
        cp "$build_dir/disk.img" "$stick_img"
        cp "$build_dir/wyrm-pc.img" "$stick2_img"
        stick_sum=$(cat "$stick_img" "$stick2_img" | head -c 134217728 | cksum)
    elif [ "$variant" = virtio ]; then
        cp "$build_dir/disk.img" "$stick_img"
        cp "$build_dir/disk.img" "$stick2_img"
        $PYTHON -c 'import sys; open(sys.argv[1], "r+b").truncate(3 << 40)' "$stick2_img"
        stick_sum=$(cat "$stick_img" "$stick2_img" | head -c 134217728 | cksum)
    elif [ "$variant" = usbboot ]; then
        cp "$build_dir/wyrm-pc.img" "$stick_img"
        cp "$build_dir/wyrm-pc.img" "$nvme_img"
        $PYTHON tests/set_part_guid.py "$nvme_img" 0123456789abcdef0123456789abcdef
        stick2_img=$nvme_img
        stick_sum=$(cat "$stick_img" "$stick2_img" | head -c 134217728 | cksum)
    fi
    if [ "$variant" = nvme ] && [ "$board" = pc ]; then
        cp "$build_dir/wyrm-pc.img" "$nvme_img"
        nvme_sum=$(cksum < "$nvme_img")
    fi
    dns_pid=
    tcp_pid=
    if [ -n "$tcp_port" ]; then
        $PYTHON tests/tcp_echo_server.py "$tcp_port" > "$LOG_DIR/tcp-$run.log" 2>&1 &
        tcp_pid=$!
        n=0
        while ! grep -q ready "$LOG_DIR/tcp-$run.log" 2>/dev/null && [ $n -lt 50 ]; do
            sleep 0.1
            n=$((n + 1))
        done
    fi
    if [ -n "$dns_port" ]; then
        $PYTHON tests/dns_server.py "$dns_port" > "$LOG_DIR/dns-$run.log" 2>&1 &
        dns_pid=$!
        n=0
        while ! grep -q ready "$LOG_DIR/dns-$run.log" 2>/dev/null && [ $n -lt 50 ]; do
            sleep 0.1
            n=$((n + 1))
        done
    fi
    $qemu_cmd $qemu_args -display none -monitor none -serial "file:$log" \
        -qmp "unix:$qmp,server=on,wait=off" 2> "$LOG_DIR/qemu-$run.err" &
    pid=$!

    last=$(printf '%s\n' "$expect" | tail -n 1)
    waited=0
    typed=
    while [ "$waited" -lt "$timeout" ] && { ! grep -qF -- "$last" "$log" ||
        [ "$(grep -cF -- "$BANNER" "$log")" -lt "${boots:-1}" ] ||
        { [ -n "$after_mark" ] && [ -n "$(after_missing)" ]; }; }; do
        # Runs that read the keyboard: type their input once the kernel is ready for it.
        if [ -n "$type_when" ] && [ -z "$typed" ] && grep -qF -- "$type_when" "$log"; then
            typed=1
            if [ -n "$pointer_steps" ]; then
                # shellcheck disable=SC2086 # pointer_steps holds several steps on purpose
                $PYTHON tests/send_pointer.py "$qmp" $pointer_steps > "$LOG_DIR/keys-$run.log" 2>&1 ||
                    echo "  NOTE    boot $run: the mouse failed (see $LOG_DIR/keys-$run.log)"
            else
                # shellcheck disable=SC2086 # type_device is empty or one word
                $PYTHON tests/send_keys.py "$qmp" "$type_text" $type_device > "$LOG_DIR/keys-$run.log" 2>&1 ||
                    echo "  NOTE    boot $run: typing failed (see $LOG_DIR/keys-$run.log)"
            fi
        fi
        sleep 1
        waited=$((waited + 1))
    done

    # Runs that check something moving: let the scene draw a few frames after the last
    # line (a change of look draws the still picture first, and on a slow machine the
    # next frame can come after the screen dump).
    [ -n "$screen_settle" ] && sleep "$screen_settle"
    check_screen
    # Runs that switch the machine off: QEMU must exit by itself, soon.
    still_running=
    if [ -n "$must_exit" ]; then
        n=0
        while kill -0 "$pid" 2>/dev/null && [ "$n" -lt 10 ]; do
            sleep 1
            n=$((n + 1))
        done
        kill -0 "$pid" 2>/dev/null && still_running=1
    fi
    kill "$pid" 2>/dev/null
    wait "$pid" 2>/dev/null
    if [ -n "$dns_pid" ]; then
        kill "$dns_pid" 2>/dev/null
        wait "$dns_pid" 2>/dev/null
    fi
    if [ -n "$tcp_pid" ]; then
        kill "$tcp_pid" 2>/dev/null
        wait "$tcp_pid" 2>/dev/null
    fi

    missing=$(printf '%s\n' "$expect" | while IFS= read -r line; do
        grep -qF -- "$line" "$log" || echo "$line"
    done)
    # A fault report must name the exact address the self-test touched.
    case "$variant" in abort | rodata | nx | null) check_far=1 ;; *) check_far= ;; esac
    [ "$variant" = guard ] && check_far=1
    if [ -n "$check_far" ]; then
        addr=$(tr -d '\r' < "$log" | sed -n 's/^Self-test: .* at \(0x[0-9a-f]*\)$/\1/p' | head -n 1)
        far="FAR_EL1:  $addr"
        # pc: CR2 holds the address; for guard, any address in the guard page.
        [ "$board" = pc ] && far="CR2:      $addr"
        [ "$variant" = guard ] && far="CR2:      $(printf '%s' "$addr" | cut -c1-15)"
        if [ -z "$addr" ] || ! grep -qF -- "$far" "$log"; then
            missing=$(printf '%s\n' "$missing" "the fault address equal to the address the self-test touched")
            missing=${missing#"${missing%%[![:space:]]*}"}
        fi
    fi
    # The sectors the disk self-test wrote must be at the end of the image file itself,
    # not just read back the same (which a wrong address would also do): byte o of
    # sector s holds (s * 31 + o * 7 + 1) mod 256, as in kernel/selftest.c.
    if [ -n "$disk_sum" ] && [ "$(cksum < "$build_dir/disk.img")" != "$disk_sum" ]; then
        missing=$(printf '%s\n' "$missing" "$build_dir/disk.img unchanged (the PC disk driver is read-only)")
        missing=${missing#"${missing%%[![:space:]]*}"}
    fi
    # Settings: the run's copy must hold exactly the file expected, and no SETTINGS.NEW;
    # every other run on virt and rpi4 shares the test disk and must write no settings.
    if [ -n "$settings_after" ]; then
        if ! build/host/fatfile "$virt_disk" get SETTINGS.TXT > "$LOG_DIR/settings-got-$run.txt" ||
            ! cmp -s "$LOG_DIR/settings-got-$run.txt" "$settings_after"; then
            missing=$(printf '%s\n' "$missing" "SETTINGS.TXT on the disk as in $settings_after")
            missing=${missing#"${missing%%[![:space:]]*}"}
        fi
        if build/host/fatfile "$virt_disk" get SETTINGS.NEW > /dev/null; then
            missing=$(printf '%s\n' "$missing" "no SETTINGS.NEW left on the disk")
            missing=${missing#"${missing%%[![:space:]]*}"}
        fi
    elif [ "$board" != pc ] && [ -x build/host/fatfile ] && [ -f "$build_dir/disk.img" ] &&
        build/host/fatfile "$build_dir/disk.img" get SETTINGS.TXT > /dev/null; then
        missing=$(printf '%s\n' "$missing" "no SETTINGS.TXT written to the shared test disk")
        missing=${missing#"${missing%%[![:space:]]*}"}
    fi
    if [ -n "$image_sum" ] && [ "$(cksum < "${uefi_drive:-$pc_boot}")" != "$image_sum" ]; then
        missing=$(printf '%s\n' "$missing" "${uefi_drive:-$pc_boot} unchanged (nothing writes the boot disk)")
        missing=${missing#"${missing%%[![:space:]]*}"}
    fi
    if [ -n "$vcon_expect" ]; then
        vcon_missing=$(printf '%s\n' "$vcon_expect" | while IFS= read -r line; do
            grep -qF -- "$line" "$vcon_log" 2>/dev/null || echo "$line (on the virtio console)"
        done)
        if [ -n "$vcon_missing" ]; then
            missing=$(printf '%s\n' "$missing" "$vcon_missing")
            missing=${missing#"${missing%%[![:space:]]*}"}
        fi
    fi
    if [ -n "$nvme_sum" ] && [ "$(cksum < "$nvme_img")" != "$nvme_sum" ]; then
        missing=$(printf '%s\n' "$missing" "$nvme_img unchanged (the NVMe driver is read-only)")
        missing=${missing#"${missing%%[![:space:]]*}"}
    fi
    # (the first 128 MiB: the 3 TiB sparse disk of the virtio run is not read whole)
    if [ -n "$stick_sum" ] && [ "$(cat "$stick_img" "$stick2_img" | head -c 134217728 | cksum)" != "$stick_sum" ]; then
        missing=$(printf '%s\n' "$missing" "$stick_img and $stick2_img unchanged (these disks are only read)")
        missing=${missing#"${missing%%[![:space:]]*}"}
    fi
    if [ "$variant" = disk ] && [ "$board" != pc ] && ! tail -c 1536 "$build_dir/disk.img" | od -An -v -tu1 |
        awk -v first=$(($(wc -c < "$build_dir/disk.img") / 512 - 3)) \
            '{ for (i = 1; i <= NF; i++) { s = first + int(n / 512); o = n % 512;
                   if ($i != (s * 31 + o * 7 + 1) % 256) bad = 1; n++ } }
             END { exit (bad || n != 1536) }'; then
        missing=$(printf '%s\n' "$missing" "the written sectors at the end of $build_dir/disk.img")
        missing=${missing#"${missing%%[![:space:]]*}"}
    fi
    # pc: the kernel must see nearly all of QEMU's 1 GiB as usable (the firmware keeps a
    # few MiB), so a memory map turned into the wrong region types cannot pass.
    if [ "$board" = pc ] && [ -z "$refused" ]; then
        mib=$(tr -d '\r' < "$log" | sed -n 's/^RAM: *\([0-9]*\) MiB usable in .*/\1/p' | head -n 1)
        if [ -z "$mib" ] || [ "$mib" -lt 900 ] || [ "$mib" -gt 1024 ]; then
            missing=$(printf '%s\n' "$missing" "900-1024 MiB usable RAM (got ${mib:-none})")
            missing=${missing#"${missing%%[![:space:]]*}"}
        fi
        # ...and the page allocator must get nearly all of it (900 MiB = 230400 pages).
        pages=$(tr -d '\r' < "$log" | sed -n 's/^Pages: *\([0-9]*\) free of .*/\1/p' | head -n 1)
        if [ -z "$pages" ] || [ "$pages" -lt 230400 ] || [ "$pages" -gt 262144 ]; then
            missing=$(printf '%s\n' "$missing" "230400-262144 free pages (got ${pages:-none})")
            missing=${missing#"${missing%%[![:space:]]*}"}
        fi
    fi
    # virt-uefidt: the kernel must be handed the device tree the loader found.
    if [ "$run" = virt-uefidt ]; then
        dt=$(tr -d '\r' < "$log" | sed -n 's/.*device tree \(0x[0-9a-f]*\).*/\1/p' | head -n 1)
        kdt=$(tr -d '\r' < "$log" | sed -n 's/^DTB: *\(0x[0-9a-f]*\).*/\1/p' | head -n 1)
        if [ -z "$dt" ] || [ "$dt" != "$kdt" ]; then
            missing=$(printf '%s\n' "$missing" "the kernel's DTB at the loader's device tree (${dt:-none}, got ${kdt:-none})")
            missing=${missing#"${missing%%[![:space:]]*}"}
        fi
    fi
    if [ "$run" = virt-uefidt ] || [ "$run" = virt-uefi ] || [ "$run" = virt-uefigic3 ] ||
        [ "$run" = virt-uefipci ] || [ "$run" = virt-uefiimage ] || [ "$run" = virt-uefihvf ] ||
        [ "$run" = virt-uefiboot ] || [ "$run" = virt-uefisata ]; then
        # ...and the UEFI memory map: the firmware's runtime memory kept, and nearly all
        # of the RAM free (900 MiB = 230400 pages).
        kept=$(tr -d '\r' < "$log" | sed -n 's/.* \([0-9]*\) KiB kept for the firmware.*/\1/p' | head -n 1)
        if [ -z "$kept" ] || [ "$kept" -eq 0 ]; then
            missing=$(printf '%s\n' "$missing" "memory kept for the firmware (got ${kept:-none} KiB)")
            missing=${missing#"${missing%%[![:space:]]*}"}
        fi
        pages=$(tr -d '\r' < "$log" | sed -n 's/^Pages: *\([0-9]*\) free of .*/\1/p' | head -n 1)
        if [ -z "$pages" ] || [ "$pages" -lt 230400 ] || [ "$pages" -gt 262144 ]; then
            missing=$(printf '%s\n' "$missing" "230400-262144 free pages (got ${pages:-none})")
            missing=${missing#"${missing%%[![:space:]]*}"}
        fi
    fi
    # virt-uefi: the firmware's map must show nearly all of QEMU's 1 GiB free.
    if [ -n "$uefi_aa64" ]; then
        mib=$(tr -d '\r' < "$log" | sed -n 's/.*Memory: \([0-9]*\) MiB free.*/\1/p' | head -n 1)
        if [ -z "$mib" ] || [ "$mib" -lt 900 ] || [ "$mib" -gt 1024 ]; then
            missing=$(printf '%s\n' "$missing" "900-1024 MiB free in the UEFI memory map (got ${mib:-none})")
            missing=${missing#"${missing%%[![:space:]]*}"}
        fi
    fi
    if [ -n "$still_running" ]; then
        missing=$(printf '%s\n' "$missing" "QEMU stopped by the machine switching itself off")
        missing=${missing#"${missing%%[![:space:]]*}"}
    fi
    if [ "$(grep -cF -- "$BANNER" "$log")" -lt "${boots:-1}" ]; then
        missing=$(printf '%s\n' "$missing" "${boots:-1} boot(s) (the banner ${boots:-1} times)")
        missing=${missing#"${missing%%[![:space:]]*}"}
    fi
    if [ -n "$after_mark" ]; then
        late=$(after_missing)
        if [ -n "$late" ]; then
            missing=$(printf '%s\n' "$missing" "$late")
            missing=${missing#"${missing%%[![:space:]]*}"}
        fi
    fi
    if [ -n "$forbid" ] && grep -qF -- "$forbid" "$log"; then
        missing=$(printf '%s\n' "$missing" "no line with \"$forbid\"")
        missing=${missing#"${missing%%[![:space:]]*}"}
    fi
    if [ -n "$screen_bad" ]; then
        missing=$(printf '%s\n' "$missing" "the boot messages on screen: $screen_bad")
        missing=${missing#"${missing%%[![:space:]]*}"}
    fi
    if [ -z "$missing" ]; then
        echo "  PASS    boot $run"
    else
        echo "  FAIL    boot $run: missing within ${timeout}s:"
        printf '%s\n' "$missing" | sed 's/^/          - /'
        echo "          console output:"
        sed 's/^/          | /' "$log"
        status=1
    fi
done

exit $status
