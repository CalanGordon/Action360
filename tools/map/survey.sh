#!/usr/bin/env bash
# tools/map/survey.sh <place.txt> <folder>
#
# Runs on GitHub's machine, in the build, never on the Mac. Measures the real place in tools/map/place.txt from
# two things the United States government gives to the public domain, and leaves what it measured in the folder:
#
# - The shape of everything, from the U.S. Geological Survey's 3D Elevation Program: the laser scan of Clark County
#   flown in 2022 (NV_ClarkCounty_B22), which Amazon holds as an Entwine Point Tile set. PDAL reads only the part
#   over the map and lays it in grids of metres about the map's middle: the highest thing in each cell (roofs,
#   trees, signs), and the bare ground.
# - The colour of the ground and the roofs, from the National Agriculture Imagery Program's photographs from the air,
#   through the Survey's image server: red, green and blue, and near infrared, in which plants stand out.
#
# Each grid is 32-bit floats in this machine's byte order, rows from the north, a row from the west; a cell with
# nothing in it is -9999. survey.txt says what each file covers. tools/bake_survey.c reads it all.
set -euo pipefail

place=$1
out=$2
mkdir -p "$out"

EPT=https://s3-us-west-2.amazonaws.com/usgs-lidar-public/NV_ClarkCo_2_B22/ept.json
NAIP=https://imagery.nationalmap.gov/arcgis/rest/services/USGSNAIPImagery/ImageServer/exportImage
AGENT=x360-homebrew-map-survey/1.0
# PDAL, the program that reads the scan, as its makers publish it for Docker: a tool of this step alone, pinned to
# one build of theirs (December 2026).
PDAL=pdal/pdal:sha-e2328934

lat=$(awk '$1 == "lat" { print $2 }' "$place")
lon=$(awk '$1 == "lon" { print $2 }' "$place")
half=$(awk '$1 == "half" { print $2 }' "$place")

# The scan is held in Web Mercator, whose metres are longer than the ground's by one over the latitude's cosine.
# The grids are laid in a transverse Mercator about the map's own middle, where a metre is a metre.
eval "$(awk -v lat="$lat" -v lon="$lon" 'BEGIN {
	pi = atan2(0, -1); R = 6378137; phi = lat * pi / 180
	printf "MX=%.3f\nMY=%.3f\nSTRETCH=%.6f\n", R * lon * pi / 180, R * log(sin(pi / 4 + phi / 2) / cos(pi / 4 + phi / 2)), 1 / cos(phi)
	e2 = 0.00669438002290; s = sin(phi); w = 1 - e2 * s * s
	printf "LAT_METRES=%.4f\nLON_METRES=%.4f\n", R * (1 - e2) / (w * sqrt(w)) * pi / 180, R / sqrt(w) * cos(phi) * pi / 180
}')"
LOCAL="+proj=tmerc +lat_0=$lat +lon_0=$lon +k=1 +x_0=0 +y_0=0 +ellps=GRS80 +units=m +no_defs"

{
	echo "# What tools/map/survey.sh measured, $(date -u +%Y-%m-%d). Grids: name, how far it reaches from the middle each"
	echo "# way in metres, a cell's side in metres, cells a side. Photographs: name, reach in metres, pixels a side."
	echo "place $lat $lon $half"
} > "$out/survey.txt"

# grid <name> <reach> <cell> <which points> <how fine to read, in the scan's own metres> <cells to fill gaps from>
grid() {
	local name=$1 reach=$2 cell=$3 which=$4 fine=$5 fill=$6
	local count spread keep kind
	count=$(awk -v r="$reach" -v c="$cell" 'BEGIN { printf "%d", 2 * r / c + 0.5 }')
	spread=$(awk -v r="$reach" -v k="$STRETCH" 'BEGIN { printf "%.1f", (r + 40) * k }')
	if [ "$which" = ground ]; then
		keep='Classification == 2'
		kind=mean
	else
		# All but what the survey marked as noise.
		keep='Classification != 7 && Classification != 18'
		kind=max
	fi
	cat > "$out/$name.json" <<JSON
[
	{
		"type": "readers.ept",
		"filename": "$EPT",
		"bounds": "([$(awk -v m="$MX" -v s="$spread" 'BEGIN { printf "%.1f, %.1f", m - s, m + s }')], [$(awk -v m="$MY" -v s="$spread" 'BEGIN { printf "%.1f, %.1f", m - s, m + s }')])",
		"resolution": $fine,
		"requests": 16
	},
	{ "type": "filters.expression", "expression": "$keep" },
	{ "type": "filters.reprojection", "out_srs": "$LOCAL" },
	{
		"type": "writers.gdal",
		"filename": "/survey/$name.bin",
		"gdaldriver": "ENVI",
		"data_type": "float32",
		"nodata": -9999,
		"output_type": "$kind",
		"resolution": $cell,
		"origin_x": -$reach,
		"origin_y": -$reach,
		"width": $count,
		"height": $count,
		"window_size": $fill
	}
]
JSON
	echo "survey: $name, $count cells a side of $cell m"
	# It writes the grid as bare floats (GDAL's ENVI form: the numbers in one file, what they are in a .hdr beside it).
	docker run --rm -v "$(cd "$out" && pwd):/survey" "$PDAL" pdal pipeline "/survey/$name.json"
	sudo chown -R "$(id -u):$(id -g)" "$out"
	cat "$out/$name.hdr" 2>/dev/null | head -n 12 || true
	rm -f "$out/$name.json" "$out/$name.hdr" "$out/$name.bin.aux.xml"
	local bytes
	bytes=$(stat -c %s "$out/$name.bin")
	if [ "$bytes" -ne $((count * count * 4)) ]; then
		echo "::error::$name.bin is $bytes bytes, not $count squared floats"
		exit 1
	fi
	echo "grid $name $reach $cell $count" >> "$out/survey.txt"
}

# photo <name> <reach> <pixels> <bands>: 0, 1, 2 are red, green, blue and 3 near infrared.
photo() {
	local name=$1 reach=$2 pixels=$3 bands=$4
	local box
	box=$(awk -v lat="$lat" -v lon="$lon" -v r="$reach" -v a="$LAT_METRES" -v o="$LON_METRES" \
		'BEGIN { printf "%.7f,%.7f,%.7f,%.7f", lon - r / o, lat - r / a, lon + r / o, lat + r / a }')
	echo "survey: $name, $pixels pixels a side"
	curl -fsS --retry 8 --retry-delay 15 --retry-all-errors --max-time 600 -A "$AGENT" -G "$NAIP" \
		--data-urlencode "bbox=$box" --data-urlencode bboxSR=4326 --data-urlencode imageSR=4326 \
		--data-urlencode "size=$pixels,$pixels" --data-urlencode format=jpg --data-urlencode compressionQuality=92 \
		--data-urlencode "bandIds=$bands" --data-urlencode interpolation=RSP_BilinearInterpolation \
		--data-urlencode f=image -o "$out/$name.jpg"
	if [ "$(head -c 2 "$out/$name.jpg" | od -An -tx1 | tr -d ' ')" != ffd8 ]; then
		echo "::error::the image server sent no photograph for $name: $(head -c 200 "$out/$name.jpg")"
		exit 1
	fi
	echo "photo $name $reach $pixels" >> "$out/survey.txt"
}

docker pull -q "$PDAL"
docker run --rm "$PDAL" pdal --version
# Near: the ground a player can be on and a little round it, as fine as the scan goes. Far: what stands round
# Near: the ground a player can be on and a little round it, as fine as the scan goes. Far: what stands round
# about, a metre a cell. The ground alone, for the land, as far as the world reaches.
grid top_near 512 0.5 all 0.3 2
grid top_far 1600 1 all 0.8 1
grid ground "$half" 4 ground 1.6 6
photo photo_near 512 3400 0,1,2
photo plants_near 512 3400 3,0,1
photo photo_far "$half" 4000 0,1,2
photo plants_far "$half" 4000 3,0,1

echo "metres $LAT_METRES $LON_METRES" >> "$out/survey.txt"
cat "$out/survey.txt"
ls -l "$out"
