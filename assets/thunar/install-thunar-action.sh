#!/usr/bin/env bash
set -euo pipefail

UCA_DIR="${XDG_CONFIG_HOME:-$HOME/.config}/Thunar"
UCA_FILE="${UCA_DIR}/uca.xml"
ZENDROP_BIN="$(command -v zendrop || echo "/usr/bin/zendrop")"
if [[ ! -x "$ZENDROP_BIN" && -x "$HOME/Projects/ZenDrop/build/zendrop" ]]; then
    ZENDROP_BIN="$HOME/Projects/ZenDrop/build/zendrop"
fi

mkdir -p "$UCA_DIR"

if [[ -f "$UCA_FILE" ]]; then
    BACKUP="${UCA_FILE}.zendrop-backup-$(date +%Y%m%d-%H%M%S)"
    cp -p "$UCA_FILE" "$BACKUP"
fi

python3 - "$UCA_FILE" "$ZENDROP_BIN" <<'PY'
import os
import sys
import tempfile
import xml.etree.ElementTree as ET

uca_path = sys.argv[1]
zendrop_bin = sys.argv[2]

if os.path.islink(uca_path):
    sys.exit(f"Refusing to overwrite symlinked Thunar config: {uca_path}")

if os.path.exists(uca_path) and os.path.getsize(uca_path) > 0:
    tree = ET.parse(uca_path)
    root = tree.getroot()
else:
    root = ET.Element("actions")
    tree = ET.ElementTree(root)

# Remove any previous ZenDrop action before inserting fresh entry (idempotent)
for act in list(root.findall("action")):
    uid = act.find("unique-id")
    if uid is not None and (uid.text or "").strip() in ("zendrop-share", "zendrop-send-nearby"):
        root.remove(act)

quoted_bin = f'"{zendrop_bin}"' if any(ch.isspace() for ch in zendrop_bin) else zendrop_bin

action = ET.SubElement(root, "action")
ET.SubElement(action, "icon").text = "io.github.zendrop.ZenDrop"
ET.SubElement(action, "name").text = "Share with ZenDrop"
ET.SubElement(action, "submenu").text = ""
ET.SubElement(action, "unique-id").text = "zendrop-share"
# Pass selected files safely after POSIX '--' as structured argv (%F) without shell interpolation
ET.SubElement(action, "command").text = f"{quoted_bin} send -- %F"
ET.SubElement(action, "description").text = "Share selected files or folders securely via ZenDrop (Nearby or Remote)"
ET.SubElement(action, "range").text = "*"
ET.SubElement(action, "patterns").text = "*"
ET.SubElement(action, "directories")
ET.SubElement(action, "audio-files")
ET.SubElement(action, "image-files")
ET.SubElement(action, "other-files")
ET.SubElement(action, "text-files")
ET.SubElement(action, "video-files")

ET.indent(tree, space="  ")
with tempfile.NamedTemporaryFile(dir=os.path.dirname(uca_path), prefix=".uca.zendrop.", delete=False) as tf:
    tmp_path = tf.name
    tree.write(tf, encoding="utf-8", xml_declaration=True)
os.chmod(tmp_path, 0o644)
os.replace(tmp_path, uca_path)
PY

echo "Installed Thunar action 'Share with ZenDrop' cleanly in $UCA_FILE"
