#!/usr/bin/env sh
set -eu

if [ -x /usr/bin/zendrop ]; then
    exec /usr/bin/zendrop integrate install --fm thunar
fi
exec zendrop integrate install --fm thunar
