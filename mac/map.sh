#!/bin/sh
# mac/map.sh
#
# Fetches the map's streets, building outlines and whatever else OpenStreetMap holds of the place in
# tools/map/place.txt, as far as the world reaches, into tools/map/osm.json.gz. The data is OpenStreetMap's, under
# the Open Database License: ASSETS.md credits it, and the file stays what it was, zipped and nothing more.
#
# Run it when place.txt changes or the map should catch up with OpenStreetMap, then commit the file. Nothing else
# comes to the Mac: the laser scan and the photographs from the air are read on GitHub's machine, by
# tools/map/survey.sh in the build.
set -eu
. "$(dirname "$0")/lib.sh"

PLACE="$ROOT/tools/map/place.txt"
OUT="$ROOT/tools/map/osm.json.gz"
[ -f "$PLACE" ] || die "there is no $PLACE"
make_tmp

# The world's square in degrees: a degree of latitude is about 110,960 m there, one of longitude less by the
# latitude's cosine.
box=$(awk '
	$1 == "lat" { lat = $2 } $1 == "lon" { lon = $2 } $1 == "half" { half = $2 }
	END {
		pi = atan2(0, -1)
		up = half / 110960
		across = half / (111320 * cos(lat * pi / 180))
		printf "%.6f,%.6f,%.6f,%.6f", lat - up, lon - across, lat + up, lon + across
	}' "$PLACE")
say "Asking OpenStreetMap for $box"
query="[out:json][timeout:240][bbox:$box];(way[building];relation[building];way[highway];way[amenity];way[landuse];way[leisure];way[natural];way[barrier];way[waterway];way[man_made];way[power];way[railway];way[shop];way[tourism];way[advertising];node[natural=tree];node[highway~\"traffic_signals|street_lamp|bus_stop|stop|crossing\"];node[amenity];node[tourism];node[shop];node[man_made];node[power];node[advertising];);out tags geom;"
curl -fsS --max-time 300 -A 'x360-homebrew-map-survey/1.0' --data-urlencode "data=$query" \
	https://overpass-api.de/api/interpreter -o "$TMP/osm.json" || die "OpenStreetMap's Overpass server didn't answer: try again in a minute"
grep -q '"elements"' "$TMP/osm.json" || die "what came back isn't the map: $(head -c 300 "$TMP/osm.json")"
ways=$(grep -c '"type": "way"' "$TMP/osm.json" || true)
[ "$ways" -gt 1000 ] || die "only $ways ways came back: the server may have cut the answer short"
gzip -9 -n -c "$TMP/osm.json" >"$OUT"
say "Wrote $OUT: $ways ways, $(wc -c <"$TMP/osm.json" | tr -d ' ') bytes, $(wc -c <"$OUT" | tr -d ' ') zipped"
