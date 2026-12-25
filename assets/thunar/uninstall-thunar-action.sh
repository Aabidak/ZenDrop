#!/usr/bin/env sh
set -eu

if [ -x /usr/bin/zendrop ]; then
    exec /usr/bin/zendrop integrate uninstall --fm thunar
fi
exec zendrop integrate uninstall --fm thunar
