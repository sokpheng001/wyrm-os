# Project: Wyrm OS
# Date: 2026-12-23
# Authors: kwan, oda, sokpheng001
#
# Packs files into a zip archive that is the same byte for byte each time: entries in
# the order given, inside one folder, with a fixed date and permissions.
# Usage: mkzip.py OUT.zip FOLDER FILE...

import os
import sys
import zipfile

DATE = (2026, 12, 21, 0, 0, 0)  # the day the fonts were approved


def main():
    if len(sys.argv) < 4:
        sys.exit("usage: mkzip.py OUT.zip FOLDER FILE...")
    out, folder, files = sys.argv[1], sys.argv[2], sys.argv[3:]
    with zipfile.ZipFile(out + ".tmp", "w", zipfile.ZIP_DEFLATED) as z:
        for path in files:
            info = zipfile.ZipInfo(folder + "/" + os.path.basename(path), DATE)
            info.external_attr = 0o644 << 16
            info.compress_type = zipfile.ZIP_DEFLATED
            with open(path, "rb") as f:
                z.writestr(info, f.read(), compresslevel=9)
    os.replace(out + ".tmp", out)


main()
