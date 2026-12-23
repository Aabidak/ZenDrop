#!/usr/bin/env bash
set -euo pipefail

UCA_DIR="${XDG_CONFIG_HOME:-$HOME/.config}/Thunar"
UCA_FILE="${UCA_DIR}/uca.xml"

if [[ ! -f "$UCA_FILE" ]]; then
    echo "No Thunar uca.xml found; nothing to remove."
    exit 0
fi

BACKUP="${UCA_FILE}.zendrop-uninstall-backup-$(date +%Y%m%d-%H%M%S)"
cp -p "$UCA_FILE" "$BACKUP"

python3 - "$UCA_FILE" <<'PY'
import os
import sys
import xml.etree.ElementTree as ET

uca_path = sys.argv[1]
tree = ET.parse(uca_path)
root = tree.getroot()

removed = 0
for act in list(root.findall("action")):
    uid = act.find("unique-id")
    if uid is not None and (uid.text or "").strip() == "zendrop-send-nearby":
        root.remove(act)
        removed += 1

ET.indent(tree, space="  ")
tmp_path = uca_path + ".zendrop.tmp"
tree.write(tmp_path, encoding="utf-8", xml_declaration=True)
os.replace(tmp_path, uca_path)
print(f"Removed {removed} ZenDrop Thunar action(s) from {uca_path}; all other actions preserved.")
PY
