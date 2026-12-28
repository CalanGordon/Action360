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
# - The mountains round the valley, from the Survey's elevation model of the country (3DEP), through its image
#   server: the land for 72 km round, laid by PDAL in grids of the map's own metres.
#
# Each grid is 32-bit floats in this machine's byte order, rows from the north, a row from the west; a cell with
# nothing in it is -9999. survey.txt says what each file covers. tools/bake_survey.c reads it all.
set -euo pipefail

place=$1
out=$2
mkdir -p "$out"

EPT=https://s3-us-west-2.amazonaws.com/usgs-lidar-public/NV_ClarkCo_2_B22/ept.json
NAIP=https://imagery.nationalmap.gov/arcgis/rest/services/USGSNAIPImagery/ImageServer/exportImage
DEM=https://elevation.nationalmap.gov/arcgis/rest/services/3DEPElevation/ImageServer/exportImage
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

# What the last survey listed, if the cache brought one back: a grid it made of the same reach and cells, from before
# each grid had a stamp of its own, is kept as a stamped one is.
before=$(cat "$out/survey.txt" 2>/dev/null || true)

{
	echo "# What tools/map/survey.sh measured, $(date -u +%Y-%m-%d). Grids: name, how far it reaches from the middle each"
	echo "# way in metres, a cell's side in metres, cells a side. Photographs: name, reach in metres, pixels a side, tiles a"
	echo "# side (name_column_row.jpg, 0_0 the north-west one)."
	echo "place $lat $lon $half"
} > "$out/survey.txt"

# grid <name> <reach> <cell> <which points> <how fine to read, in the scan's own metres> <cells to fill gaps from>
grid() {
	local name=$1 reach=$2 cell=$3 which=$4 fine=$5 fill=$6
	local count spread keep kind
	count=$(awk -v r="$reach" -v c="$cell" 'BEGIN { printf "%d", 2 * r / c + 0.5 }')
	spread=$(awk -v r="$reach" -v k="$STRETCH" 'BEGIN { printf "%.1f", (r + 40) * k }')
	# A grid the last survey made of the same place in the same way is kept: reading the scan takes a quarter of an
	# hour.
	local stamp="$name $reach $cell $which $fine $fill $lat $lon"
	local known=
	if [ -f "$out/$name.stamp" ]; then
		if [ "$(cat "$out/$name.stamp")" = "$stamp" ]; then
			known=1
		fi
	elif grep -qx "grid $name $reach $cell $count" <<< "$before"; then
		known=1
	fi
	if [ -n "$known" ] && [ -f "$out/$name.bin" ] &&
		[ "$(stat -c %s "$out/$name.bin")" -eq $((count * count * 4)) ]; then
		echo "survey: $name, kept from the last survey"
		echo "$stamp" > "$out/$name.stamp"
		echo "grid $name $reach $cell $count" >> "$out/survey.txt"
		return
	fi
	pdal_ready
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
	echo "$stamp" > "$out/$name.stamp"
	echo "grid $name $reach $cell $count" >> "$out/survey.txt"
}

# photo <name> <reach> <pixels a side> <bands> <tiles a side>
#
# A photograph in Web Mercator, its pixels square on the ground. The image server is slow to draw a large picture and
# often gives up on one, so a photograph is asked for in tiles, each small enough to come quickly, tile 0_0 the
# north-west one; and a tile already here from a survey made the same way is kept.
photo() {
	local name=$1 reach=$2 pixels=$3 bands=$4 tiles=$5
	local x0 y0 x1 y1 down
	read -r x0 y0 x1 y1 down <<< "$(awk -v lat="$lat" -v lon="$lon" -v r="$reach" -v a="$LAT_METRES" -v o="$LON_METRES" -v p="$pixels" -v t="$tiles" '
		function my(deg) { return 6378137 * log(sin(pi / 4 + deg * pi / 360) / cos(pi / 4 + deg * pi / 360)) }
		BEGIN {
			pi = atan2(0, -1)
			x0 = 6378137 * (lon - r / o) * pi / 180; x1 = 6378137 * (lon + r / o) * pi / 180
			y0 = my(lat - r / a); y1 = my(lat + r / a)
			printf "%.3f %.3f %.3f %.3f %d", x0, y0, x1, y1, int(p * (y1 - y0) / (x1 - x0) / t + 0.5) * t
		}')"
	local across=$((pixels / tiles)) each=$((down / tiles))
	local stamp="$name $reach $pixels $bands $tiles $lat $lon"
	echo "survey: $name, $pixels by $down pixels in $((tiles * tiles)) tiles"
	local i j file box
	for ((j = 0; j < tiles; j++)); do
		for ((i = 0; i < tiles; i++)); do
			file="$out/${name}_${i}_${j}.jpg"
			if [ -f "$file.stamp" ] && [ "$(cat "$file.stamp")" = "$stamp" ] && [ -s "$file" ]; then
				echo "survey: $name, tile $i $j kept from the last survey"
				continue
			fi
			box=$(awk -v x0="$x0" -v y0="$y0" -v x1="$x1" -v y1="$y1" -v i="$i" -v j="$j" -v t="$tiles" 'BEGIN {
				w = (x1 - x0) / t; h = (y1 - y0) / t
				printf "%.3f,%.3f,%.3f,%.3f", x0 + i * w, y1 - (j + 1) * h, x0 + (i + 1) * w, y1 - j * h
			}')
			curl -fsS --retry 12 --retry-delay 20 --retry-all-errors --max-time 300 -A "$AGENT" -G "$NAIP" \
				--data-urlencode "bbox=$box" --data-urlencode bboxSR=3857 --data-urlencode imageSR=3857 \
				--data-urlencode "size=$across,$each" --data-urlencode format=jpg --data-urlencode compressionQuality=92 \
				--data-urlencode "bandIds=$bands" --data-urlencode interpolation=RSP_BilinearInterpolation \
				--data-urlencode f=image -o "$file"
			if [ "$(head -c 2 "$file" | od -An -tx1 | tr -d ' ')" != ffd8 ]; then
				echo "::error::the image server sent no photograph for $name, tile $i $j: $(head -c 200 "$file")"
				exit 1
			fi
			echo "$stamp" > "$file.stamp"
		done
	done
	echo "photo $name $reach $pixels $tiles" >> "$out/survey.txt"
}

# heights <name> <reach> <cell> <pixels a side to ask for>
#
# The land far round, for the mountains on the skyline: the Survey's elevation model, asked of its image server as
# a GeoTIFF of metres over the sea, which PDAL lays in a grid of the map's own metres as it does the scan.
heights() {
	local name=$1 reach=$2 cell=$3 pixels=$4
	local count box bytes
	count=$(awk -v r="$reach" -v c="$cell" 'BEGIN { printf "%d", 2 * r / c + 0.5 }')
	local stamp="$name $reach $cell $pixels $lat $lon"
	if [ -f "$out/$name.stamp" ] && [ "$(cat "$out/$name.stamp")" = "$stamp" ] && [ -f "$out/$name.bin" ] &&
		[ "$(stat -c %s "$out/$name.bin")" -eq $((count * count * 4)) ]; then
		echo "survey: $name, kept from the last survey"
		echo "grid $name $reach $cell $count" >> "$out/survey.txt"
		return
	fi
	pdal_ready
	# A little more than the grid covers, in Web Mercator's own metres.
	box=$(awk -v mx="$MX" -v my="$MY" -v r="$reach" -v k="$STRETCH" 'BEGIN {
		s = r * k * 1.04
		printf "%.3f,%.3f,%.3f,%.3f", mx - s, my - s, mx + s, my + s
	}')
	echo "survey: $name, $count cells a side of $cell m"
	curl -fsS --retry 12 --retry-delay 20 --retry-all-errors --max-time 300 -A "$AGENT" -G "$DEM" \
		--data-urlencode "bbox=$box" --data-urlencode bboxSR=3857 --data-urlencode imageSR=3857 \
		--data-urlencode "size=$pixels,$pixels" --data-urlencode format=tiff --data-urlencode pixelType=F32 \
		--data-urlencode interpolation=RSP_BilinearInterpolation --data-urlencode f=image -o "$out/$name.tif"
	case "$(head -c 2 "$out/$name.tif")" in
		II | MM) ;;
		*)
			echo "::error::the image server sent no heights for $name: $(head -c 200 "$out/$name.tif")"
			exit 1
			;;
	esac
	cat > "$out/$name.json" <<JSON
[
	{ "type": "readers.gdal", "filename": "/survey/$name.tif", "header": "Z" },
	{ "type": "filters.reprojection", "in_srs": "EPSG:3857", "out_srs": "$LOCAL" },
	{
		"type": "writers.gdal",
		"filename": "/survey/$name.bin",
		"gdaldriver": "ENVI",
		"data_type": "float32",
		"nodata": -9999,
		"output_type": "mean",
		"resolution": $cell,
		"origin_x": -$reach,
		"origin_y": -$reach,
		"width": $count,
		"height": $count,
		"window_size": 2
	}
]
JSON
	docker run --rm -v "$(cd "$out" && pwd):/survey" "$PDAL" pdal pipeline "/survey/$name.json"
	sudo chown -R "$(id -u):$(id -g)" "$out"
	cat "$out/$name.hdr" 2>/dev/null | head -n 12 || true
	rm -f "$out/$name.json" "$out/$name.hdr" "$out/$name.bin.aux.xml" "$out/$name.tif"
	bytes=$(stat -c %s "$out/$name.bin")
	if [ "$bytes" -ne $((count * count * 4)) ]; then
		echo "::error::$name.bin is $bytes bytes, not $count squared floats"
		exit 1
	fi
	echo "$stamp" > "$out/$name.stamp"
	echo "grid $name $reach $cell $count" >> "$out/survey.txt"
}

# PDAL is fetched when the first grid needs it.
pdal_fetched=
pdal_ready() {
	[ -z "$pdal_fetched" ] || return 0
	docker pull -q "$PDAL"
	docker run --rm "$PDAL" pdal --version
	pdal_fetched=1
}

# Near: the ground a player can be on and a little round it, as fine as the scan goes. Far: what stands round
# about, a metre a cell. The ground alone, for the land, as far as the world reaches.
# The land far round, for the skyline. Then the photographs.
# Whole photographs from before they came in tiles are of no more use.
rm -f "$out"/photo_near.jpg "$out"/plants_near.jpg "$out"/photo_far.jpg "$out"/plants_far.jpg
grid top_near 512 0.5 all 0.3 2
grid top_far 1600 1 all 0.8 1
grid ground "$half" 4 ground 1.6 6
heights hills_near 18000 24 2048
heights hills_far 72000 90 2048
photo photo_near 512 3400 0,1,2 2
photo plants_near 512 3400 3,0,1 2
photo photo_far "$half" 4000 0,1,2 2
photo plants_far "$half" 4000 3,0,1 2

echo "metres $LAT_METRES $LON_METRES" >> "$out/survey.txt"
cat "$out/survey.txt"
ls -l "$out"
