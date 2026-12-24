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
import tempfile
import xml.etree.ElementTree as ET

uca_path = sys.argv[1]
if os.path.islink(uca_path):
    sys.exit(f"Refusing to overwrite symlinked Thunar config: {uca_path}")

tree = ET.parse(uca_path)
root = tree.getroot()

removed = 0
for act in list(root.findall("action")):
    uid = act.find("unique-id")
    if uid is not None and (uid.text or "").strip() in ("zendrop-share", "zendrop-send-nearby"):
        root.remove(act)
        removed += 1

ET.indent(tree, space="  ")
with tempfile.NamedTemporaryFile(dir=os.path.dirname(uca_path), prefix=".uca.zendrop.", delete=False) as tf:
    tmp_path = tf.name
    tree.write(tf, encoding="utf-8", xml_declaration=True)
os.chmod(tmp_path, 0o644)
os.replace(tmp_path, uca_path)
print(f"Removed {removed} ZenDrop Thunar action(s) from {uca_path}; all other actions preserved.")
PY
