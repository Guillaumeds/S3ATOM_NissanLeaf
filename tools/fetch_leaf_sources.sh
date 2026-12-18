#!/bin/sh
# Download open Leaf diagnostic sources that we use locally but don't redistribute in this public repo
# (their fault-code titles come from Nissan's service manual). Puts them in data/leaf/local/ (git-ignored);
# tools/leafdiag.py picks them up automatically.
set -e
cd "$(dirname "$0")/../data/leaf"
mkdir -p local
if [ -d local/canair/.git ]; then git -C local/canair pull -q; else
  git clone -q --depth 1 https://github.com/philipkocanda/canair local/canair; fi
echo "canair $(git -C local/canair rev-parse --short HEAD): $(ls local/canair/profiles/nissan-leaf-ze1-ev/ecus | wc -l) ECU files"
