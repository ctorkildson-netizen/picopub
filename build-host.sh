#!/bin/sh
# build-host.sh -- build the PC versions (ppdump, and pphost when it's there)
set -e
cd "$(dirname "$0")"
M=modules/miniz
mkdir -p build-host
CORE="src/book.c src/text.c src/foldtab.c src/html.c src/conv.c src/epub.c $M/miniz.c $M/miniz_tinfl.c $M/miniz_zip.c host/pf_host.c"
FLAGS="-O1 -g -Wall -Wextra -Wno-unused-parameter -Isrc -I$M -DMINIZ_NO_STDIO -DMINIZ_NO_TIME -DMINIZ_NO_DEFLATE_APIS"
gcc $FLAGS -o build-host/ppdump host/ppdump.c $CORE
if [ -f host/pphost.c ]; then gcc $FLAGS -o build-host/pphost host/pphost.c src/layout.c src/reader.c src/rfonts.c $CORE; fi
