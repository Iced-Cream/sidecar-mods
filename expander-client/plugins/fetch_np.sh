#!/bin/bash
# SPDX-License-Identifier: GPL-3.0-or-later
# Fetches what upstream's noiseplethora plugin is built from and its repository does not hold, at pinned commits:
#   fetch_np.sh DIR
# DIR/np     Befaco's Noise Plethora, the commit upstream's own fetch.sh names (its algorithms: GPL-3.0-or-later, one CC BY-SA 4.0)
# DIR/Audio  the Teensy Audio Library (PJRC, MIT), whose objects upstream takes from an installed Teensyduino 1.62; the
#            files used here last changed on 2023-09-06, so this commit's are the same
set -euo pipefail
DIR=${1:?usage: fetch_np.sh DIR}
get() {   # folder, repository, commit (run again, it only checks the commit out)
  git init -q "$DIR/$1"
  git -C "$DIR/$1" fetch -q --depth 1 "https://github.com/$2.git" "$3"
  git -C "$DIR/$1" checkout -q --detach "$3"
  echo "$2 at $(git -C "$DIR/$1" rev-parse --short HEAD)"
}
mkdir -p "$DIR"
get np Befaco/Noise_plethora 6dea19646f8acefa81cd12314fbb79c7776f1023
get Audio PaulStoffregen/Audio 3039be2773e86daf1f381a1e8bdc1e6a55ed11f1
touch "$DIR/stamp"
