#!/bin/bash
# build-deliveries.sh КАТАЛОГ: собирает из пакетов платформы поставки для обеих Ubuntu (D-139) и
# проверяет ту, что для этого компьютера, её же сервером. Запускать в корне репозитория.
set -euo pipefail
packages=$1
# Архивы Windows приходят в подкаталогах: upload-artifact сохраняет путь от их общего каталога.
find "$packages" -mindepth 2 -type f -name 'platform-*' -exec mv -t "$packages" {} +

linux_client=$(echo "$packages"/platform-*-ubuntu-24.04.tar.gz)
windows_client=$(echo "$packages"/platform-*-windows-release.zip)
for server in "$packages"/platform-*-ubuntu-2?.04.tar.gz; do
  cmake "-DSERVER=$server" "-DLINUX_CLIENT=$linux_client" "-DWINDOWS_CLIENT=$windows_client" \
    "-DOUTPUT=$packages" -P cmake/BuildDelivery.cmake
done

. /etc/os-release
work=$(mktemp -d)
tar xzf "$packages"/platform-*-ubuntu-"$VERSION_ID"-delivery.tar.gz -C "$work" --strip-components=1
touch "$work/server.conf"
"$work/bin/platform_server" --config "$work/server.conf" check-delivery | tee "$work/output"
[ "$(grep -c '^Клиент ' "$work/output")" = 2 ]
