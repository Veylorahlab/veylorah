#!/bin/sh
# Fetch the upstream submodules at the commits pinned by this tree.
set -e
cd "$(dirname "$0")/../.."
git submodule update --init --force
