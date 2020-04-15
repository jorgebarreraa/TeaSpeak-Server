#!/bin/bash

BUILD_PATH=$1
if [[ -z "${BUILD_PATH}" ]]; then
    echo "Missing versions path!"
    exit 1
fi

rm -r env
mkdir env && de env
[[ $? -ne 0 ]] && {
  echo "Failed to create the env"
  exit 1
}
cp -r ../../../git-teaspeak/default_files/{certs,commanddocs,geoloc,resources,,*.sh} .
[[ $? -ne 0 ]] && {
  echo "Failed to copy env"
  exit 1
}

cp -r ../../../music/providers .
[[ $? -ne 0 ]] && {
  echo "Failed to copy providers"
  exit 1
}
#
cp ../../environment/TeaSpeakServer .
[[ $? -ne 0 ]] && {
  echo "Failed to copy server"
  exit 1
}
cd ..

./generate_version.sh "${BUILD_PATH}" || {
    echo "Failed to generate version! ($?)"
    exit 1
}

./generate_libraries.sh || {
    echo "Failed to generate libraries! ($?)"
    exit 1
}

./package_server.sh "${BUILD_PATH}" || {
    echo "Failed to package server! ($?)"
    exit 1
}

./deploy_build.sh "${BUILD_PATH}" || {
    echo "Failed to deploy package! ($?)"
    exit 1
}