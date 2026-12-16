#!/bin/sh
set -e
. ./headers.sh

for PROJECT in $PROJECTS; do
  if (cd $PROJECT && $MAKE -n package >/dev/null 2>&1); then
    (cd $PROJECT && $MAKE package)
  else
    echo "package.sh: skipping $PROJECT (no package target)"
  fi
done
