#!/bin/sh
# Refreshes the .ts files from the sources and fills them from fill.py.
cd "$(dirname "$0")/.." || exit 1
LUPDATE=/usr/lib/qt6/bin/lupdate
[ -x "$LUPDATE" ] || LUPDATE=lupdate
for l in es zh_CN pt it fr; do
    "$LUPDATE" -silent -no-obsolete -locations none src -ts translations/dbooks_$l.ts 2>&1 | grep -v "lacks Q_OBJECT"
done
python3 translations/fill.py
