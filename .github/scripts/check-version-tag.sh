#!/bin/bash
# check-version-tag.sh v1.4.2: можно ли выпустить эту версию. Запускать в корне репозитория, метки
# должны быть скачаны.
set -euo pipefail
tag=$1

if ! [[ $tag =~ ^v(0|[1-9][0-9]*)\.(0|[1-9][0-9]*)\.(0|[1-9][0-9]*)$ ]]; then
  echo "Метка $tag: нужна вида v1.4.2"
  exit 1
fi
line="${BASH_REMATCH[1]}.${BASH_REMATCH[2]}"
patch=${BASH_REMATCH[3]}

version=$(sed -nE 's/^project\(Platform VERSION ([0-9.]+) .*/\1/p' CMakeLists.txt)
if [ "v$version" != "$tag" ]; then
  echo "Метка $tag, а в CMakeLists.txt версия $version"
  exit 1
fi

# В исправлениях одной версии открытые заголовки не меняются (D-088): модули, собранные с 1.4.1,
# должны работать и с 1.4.2.
for other in $(git tag --list "v$line.*" --sort=-version:refname); do
  if [ "$other" != "$tag" ] && [ "${other##*.}" -lt "$patch" ]; then
    if ! git diff --quiet "$other" HEAD -- kernel/include storage/include; then
      echo "Открытые заголовки изменились после $other, номер $tag не подходит: увеличьте второе число версии"
      git diff --stat "$other" HEAD -- kernel/include storage/include
      exit 1
    fi
    echo "Открытые заголовки те же, что в $other"
    exit 0
  fi
done
echo "Первый выпуск $line, сравнивать не с чем"
