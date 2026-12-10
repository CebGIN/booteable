#!/usr/bin/env python3
import argparse
import struct
import sys

SECTOR = 2048
TOTAL_SECTORS = 64
ROOT_LBA = 22
EFI_LBA = 23
BOOT_LBA = 24
ISOLINUX_LBA = 25
SVD_ROOT_LBA = 40
SVD_EFI_LBA = 41
SVD_BOOT_LBA = 42
SVD_ISOLINUX_LBA = 43
CATALOG_LBA = 20


def put_le16(data, offset, value):
    struct.pack_into("<H", data, offset, value & 0xFFFF)


def put_le32(data, offset, value):
    struct.pack_into("<I", data, offset, value & 0xFFFFFFFF)


def put_be16(data, offset, value):
    struct.pack_into(">H", data, offset, value & 0xFFFF)


def put_be32(data, offset, value):
    struct.pack_into(">I", data, offset, value & 0xFFFFFFFF)


def lower(text):
    return text.lower()


def make_record(lba, size, directory, name, joliet, rock_ridge):
    identifier = len(name) * 2 if joliet else len(name)
    system_use = 4 + (0 if not name or not rock_ridge else 5 + len(name))
    length = 33 + identifier + (1 if identifier % 2 == 0 else 0) + system_use
    length = (length + 1) & ~1

    record = bytearray(length)
    record[0] = length
    put_le32(record, 2, lba)
    put_be32(record, 6, lba)
    put_le32(record, 10, size)
    put_be32(record, 14, size)
    record[25] = 0x02 if directory else 0x00
    record[32] = identifier
    if joliet:
        for index, character in enumerate(name):
            put_be16(record, 33 + index * 2, ord(character))
    else:
        encoded = name.encode("ascii")
        record[33:33 + len(encoded)] = encoded
    if rock_ridge:
        position = 33 + identifier + (1 if identifier % 2 == 0 else 0)
        record[position:position + 4] = b"RR\x04\x01"
        if name:
            rr_name = lower(name).encode("ascii")
            record[position + 4:position + 6] = b"NM"
            record[position + 6] = 5 + len(rr_name)
            record[position + 7] = 1
            record[position + 8] = 0
            record[position + 9:position + 9 + len(rr_name)] = rr_name
    return bytes(record)


def make_root_record(lba, rock_ridge):
    record = bytearray(make_record(lba, SECTOR, True, "", False, rock_ridge))
    record[32] = 1
    record[33] = 0
    return bytes(record)


def make_descriptor(kind, label, joliet, rock_ridge, root_lba):
    descriptor = bytearray(SECTOR)
    descriptor[0] = kind
    descriptor[1:6] = b"CD001"
    descriptor[6] = 1
    if joliet:
        descriptor[88:91] = b"%/E"
        for index in range(16):
            put_be16(descriptor, 40 + index * 2,
                     ord(label[index]) if index < len(label) else 0x20)
    else:
        encoded = label.encode("ascii")
        descriptor[40:40 + len(encoded)] = encoded
        for index in range(len(encoded), 32):
            descriptor[40 + index] = 0x20
    put_le32(descriptor, 80, TOTAL_SECTORS)
    put_le32(descriptor, 84, TOTAL_SECTORS)
    if joliet:
        descriptor[87] = 3
    put_le16(descriptor, 120, 1)
    put_le16(descriptor, 122, 1)
    put_le16(descriptor, 128, SECTOR)
    put_le16(descriptor, 130, SECTOR)
    put_le32(descriptor, 140, 10)
    put_le32(descriptor, 144, 10)
    put_le32(descriptor, 148, 10)
    root = make_root_record(root_lba, rock_ridge)
    descriptor[156:156 + len(root)] = root
    return bytes(descriptor)


def make_catalog(bios, uefi, corrupt):
    catalog = bytearray(SECTOR)
    catalog[0] = 1
    catalog[1] = 0x00 if bios else 0xEF
    catalog[28:32] = b"\x55\xAA\x55\xAA"
    checksum = sum(struct.unpack_from("<16H", catalog, 0)) & 0xFFFF
    put_le16(catalog, 4, (-checksum) & 0xFFFF)
    if corrupt:
        catalog[4] ^= 0x01

    position = 32
    catalog[position] = 0x88
    put_le16(catalog, position + 4, 1)
    put_le32(catalog, position + 6, 21)
    position += 32

    if bios and uefi:
        catalog[position] = 0x90
        catalog[position + 1] = 0xEF
        put_le16(catalog, position + 2, 1)
        position += 32
        catalog[position] = 0x88
        put_le16(catalog, position + 4, 1)
        put_le32(catalog, position + 6, 21)
    return bytes(catalog)


def build_iso(options):
    image = bytearray(SECTOR * TOTAL_SECTORS)

    def write(lba, data):
        offset = lba * SECTOR
        image[offset:offset + min(len(data), SECTOR)] = data[:SECTOR]

    write(16, make_descriptor(1, options.label, False, options.rock_ridge,
                              ROOT_LBA))
    if options.joliet:
        write(17, make_descriptor(2, options.label, True, False,
                                  SVD_ROOT_LBA))

    if options.bios or options.uefi:
        boot = bytearray(SECTOR)
        boot[0] = 0
        boot[1:6] = b"CD001"
        boot[6] = 1
        boot[8:31] = b"EL TORITO SPECIFICATION"
        put_le32(boot, 71, CATALOG_LBA)
        put_le32(boot, 75, CATALOG_LBA)
        write(18, bytes(boot))
        write(20, make_catalog(options.bios, options.uefi, False))
        write(21, bytes([0xAA]) * SECTOR)

    terminator = bytearray(SECTOR)
    terminator[0] = 255
    terminator[1:6] = b"CD001"
    terminator[6] = 1
    write(19, bytes(terminator))

    def build_tree(joliet, root_lba, efi_lba, boot_lba, isolinux_lba):
        rock_ridge = options.rock_ridge and not joliet

        def name(text):
            return lower(text) if joliet else text

        root = b"".join(
            (
                make_record(efi_lba, SECTOR, True, name("EFI"), joliet,
                            rock_ridge),
                make_record(isolinux_lba, SECTOR, True, name("ISOLINUX"),
                            joliet, rock_ridge),
                make_record(30, 64, False, name("README.TXT"), joliet,
                            rock_ridge),
                make_record(31, 128, False, name("KERNEL"), joliet,
                            rock_ridge),
            )
        )
        efi = make_record(boot_lba, SECTOR, True, name("BOOT"), joliet,
                          rock_ridge)
        boot = b""
        if options.efi:
            boot = make_record(32, 512, False, name("BOOTX64.EFI"), joliet,
                               rock_ridge)
        isolinux = b""
        if options.isolinux:
            isolinux += make_record(33, SECTOR, False, name("ISOLINUX.BIN"),
                                    joliet, rock_ridge)
        isolinux += make_record(34, 128, False, name("ISOLINUX.CFG"), joliet,
                                rock_ridge)
        isolinux += make_record(35, 256, False, name("MODULE.C32"), joliet,
                                rock_ridge)
        write(root_lba, root)
        write(efi_lba, efi)
        write(boot_lba, boot)
        write(isolinux_lba, isolinux)

    build_tree(False, ROOT_LBA, EFI_LBA, BOOT_LBA, ISOLINUX_LBA)
    if options.joliet:
        build_tree(True, SVD_ROOT_LBA, SVD_EFI_LBA, SVD_BOOT_LBA,
                   SVD_ISOLINUX_LBA)
    return bytes(image)


def build_raw_gpt():
    image = bytearray(1024 * SECTOR)
    image[510] = 0x55
    image[511] = 0xAA
    image[450] = 0xEE
    put_le32(image, 454, 1)
    put_le32(image, 458, 1023)
    image[512:520] = b"EFI PART"
    return bytes(image)


def main():
    parser = argparse.ArgumentParser(
        description="Genera imágenes deterministas para probar la inspección.")
    parser.add_argument("--output", required=True)
    parser.add_argument("--label", default="TESTISO")
    parser.add_argument("--no-joliet", action="store_true")
    parser.add_argument("--rock-ridge", action="store_true")
    parser.add_argument("--no-bios", action="store_true")
    parser.add_argument("--no-uefi", action="store_true")
    parser.add_argument("--no-efi", action="store_true")
    parser.add_argument("--no-isolinux", action="store_true")
    parser.add_argument("--raw-gpt", action="store_true")
    options = parser.parse_args()
    options.joliet = not options.no_joliet
    options.bios = not options.no_bios
    options.uefi = not options.no_uefi
    options.efi = not options.no_efi
    options.isolinux = not options.no_isolinux

    image = build_raw_gpt() if options.raw_gpt else build_iso(options)
    with open(options.output, "wb") as output:
        output.write(image)
    print(f"make-test-iso: {options.output} ({len(image)} bytes)")
    return 0


if __name__ == "__main__":
    sys.exit(main())
