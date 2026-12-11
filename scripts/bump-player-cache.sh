#!/bin/sh
# Bump the ?v= on the vendored player's scripts so the 10-minute pages cache
# can never serve an old player after a deploy. Run before committing.
html=/opt/data/nds-dev/projects/christmas/docs/player/index.html
v=$(date +%Y%m%d%H%M)
sed -i "/\.js/s/?v=[0-9]*/?v=$v/g" "$html"
grep -o 'src="[^"]*"' "$html"
