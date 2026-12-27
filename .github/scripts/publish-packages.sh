#!/bin/bash
# publish-packages.sh КАТАЛОГ: выкладывает пакеты платформы в репозиторий релизов (D-126). Метка
# версии - новый релиз, ветка dev - предварительный релиз dev, один и тот же при каждом push.
# GH_REPO и GH_TOKEN - репозиторий релизов и токен для него, GITHUB_* задаёт GitHub Actions.
set -euo pipefail
cd "$1"
# Архивы Windows приходят в подкаталогах: upload-artifact сохраняет путь от их общего каталога.
find . -mindepth 2 -type f -name 'platform-*' -exec mv -t . {} +
sha256sum platform-*.tar.gz platform-*.zip > SHA256SUMS
files=(platform-*.tar.gz platform-*.zip SHA256SUMS)

if [ "$GITHUB_REF_TYPE" = tag ]; then
  # Релиз с этой версией уже есть - ошибка: выпущенное не меняется.
  gh release create "$GITHUB_REF_NAME" "${files[@]}" --title "Платформа ${GITHUB_REF_NAME#v}" \
    --notes "Что внутри и как собрать модуль - README.md в архиве. Контрольные суммы - SHA256SUMS."
else
  gh release view dev > /dev/null 2>&1 ||
    gh release create dev --prerelease --title "Предварительный пакет" --notes "Ещё не готов"
  gh release upload dev "${files[@]}" --clobber
  gh release edit dev --notes "Последняя сборка, прошедшая проверку: коммит ${GITHUB_SHA:0:12}, $(date -u '+%Y-%m-%d %H:%M') UTC. Меняется без предупреждения, для работы берите обычный релиз."
fi
