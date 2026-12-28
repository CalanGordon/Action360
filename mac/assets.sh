#!/bin/sh
# mac/assets.sh
#
# Rebuilds tools/assets.txt and ASSETS.md from tools/assets.want: asks Poly Haven (polyhaven.com) which files each
# wanted texture and model is, and writes down each file's MD5 sum, size, place and address, and who made each thing.
# Nothing but those two lists is fetched to the Mac: the build fetches the files themselves on GitHub's machine, holds
# each to its sum, and keeps them in its cache (.github/workflows/build.yml, "Fetch the assets").
#
# Run it after changing tools/assets.want, then commit the two files it wrote.
set -eu
. "$(dirname "$0")/lib.sh"

case "${1:-}" in
-h | --help)
	sed -n '2,9s/^# \{0,1\}//p' "$0"
	exit 0
	;;
esac

repo_init
make_tmp

# Poly Haven asks those who use its API to name themselves; this names the tool and no person.
agent='x360-homebrew-asset-list/1.0'
api() { curl -sS -f -A "$agent" --connect-timeout 15 --max-time 60 --retry 2 -o "$2" "https://api.polyhaven.com/$1"; }

count=0
: >"$TMP/wants.txt"
while read -r kind name size; do
	case "$kind" in
	texture | model | sky) ;;
	*) continue ;;
	esac
	api "files/$name" "$TMP/files_$name.json" || die "Poly Haven has no files for $name"
	api "info/$name" "$TMP/info_$name.json" || die "Poly Haven has no record of $name"
	printf '%s %s %s\n' "$kind" "$name" "$size" >>"$TMP/wants.txt"
	count=$((count + 1))
done <"$ROOT/tools/assets.want"
[ "$count" -gt 0 ] || die "tools/assets.want names nothing"

cat >"$TMP/list.js" <<'EOF'
ObjC.import('Foundation');
function read(path) {
	return $.NSString.stringWithContentsOfFileEncodingError(path, $.NSUTF8StringEncoding, null).js;
}
function write(path, text) {
	$(text).writeToFileAtomicallyEncodingError(path, true, $.NSUTF8StringEncoding, null);
}
function run(argv) {
	const tmp = argv[0];
	const root = argv[1];
	const files = [];
	const credits = [];
	let bytes = 0;
	const add = (path, file) => {
		if (!file || !file.url || !file.md5)
			throw new Error('no file for ' + path);
		files.push(file.md5 + ' ' + file.size + ' ' + path + ' ' + file.url);
		bytes += file.size;
	};
	for (const line of read(tmp + '/wants.txt').split('\n')) {
		if (!line)
			continue;
		const [kind, name, size] = line.split(' ');
		const all = JSON.parse(read(tmp + '/files_' + name + '.json'));
		const info = JSON.parse(read(tmp + '/info_' + name + '.json'));
		const before = bytes;
		if (kind === 'texture') {
			// Its colour, its normals as OpenGL has them, and its shade, roughness and metal in one picture.
			for (const map of ['Diffuse', 'nor_gl', 'arm']) {
				const of = all[map] && all[map][size] && all[map][size].jpg;
				if (!of && map !== 'arm')
					throw new Error(name + ' has no ' + map + ' at ' + size);
				if (of)
					add('textures/' + name + '/' + map + '.jpg', of);
			}
		} else if (kind === 'sky') {
			// The whole sky as one picture a screen can show.
			add('skies/' + name + '/sky.jpg', all.tonemapped);
		} else {
			const gltf = all.gltf && all.gltf[size] && all.gltf[size].gltf;
			if (!gltf)
				throw new Error(name + ' has no glTF at ' + size);
			add('models/' + name + '/' + name + '.gltf', gltf);
			for (const part of Object.keys(gltf.include || {}).sort()) {
				// The pictures the game makes no use of stay where they are.
				if (/_(arm|rough|metal|disp|displacement|ao|spec|nor_dx)_/i.test(part))
					continue;
				add('models/' + name + '/' + part, gltf.include[part]);
			}
		}
		credits.push('| [' + info.name + '](https://polyhaven.com/a/' + name + ') | ' + kind + ' | ' +
			Object.keys(info.authors || {}).join(', ') + ' | ' + ((bytes - before) / 1048576).toFixed(1) + ' MB |');
	}
	write(root + '/tools/assets.txt', files.join('\n') + '\n');
	const head = [
		'# Assets',
		'',
		'## The map',
		'',
		'The map is a real place, the block round 4111 Boulder Highway in Las Vegas, made by the build from open surveys of',
		'it (`tools/map`, `tools/bake_city.c`). No business\'s name, sign or logo is in the game: the shapes are the place\'s,',
		'the names are not.',
		'',
		'- **Streets and building outlines:** © [OpenStreetMap](https://www.openstreetmap.org/copyright) contributors, under',
		'  the [Open Database License](https://opendatacommons.org/licenses/odbl/1-0/). `tools/map/osm.json.gz` is that data',
		'  as OpenStreetMap gave it, fetched by `mac/map.sh`.',
		'- **The heights of the ground, the buildings and the trees:** the U.S. Geological Survey\'s 3D Elevation Program, a',
		'  laser scan from the air (`NV_ClarkCo_2_B22`, flown in 2022). Public domain.',
		'- **The mountains on the skyline:** the same program\'s elevation model of the land for 72 km round. Public',
		'  domain.',
		'- **The colours of the ground and the roofs:** the U.S. Department of Agriculture\'s National Agriculture Imagery',
		'  Program, photographs from the air, served by the U.S. Geological Survey. Public domain.',
		'',
		'## Textures, models and the sky',
		'',
		'The textures, models and sky below are other people\'s work, published by [Poly Haven](https://polyhaven.com)',
		'under [CC0 1.0](https://creativecommons.org/publicdomain/zero/1.0/): public domain, free for any use, no credit',
		'asked. They are credited here all the same. The build fetches them (`tools/assets.txt`) and builds them into the',
		'game; none of their files is kept in this repository.',
		'',
		'This file is written by `mac/assets.sh` from `tools/assets.want`.',
		'',
		'| Asset | Kind | By | Fetched |',
		'|---|---|---|---|',
	];
	write(root + '/ASSETS.md', head.concat(credits).join('\n') + '\n');
	return files.length + ' files, ' + (bytes / 1048576).toFixed(0) + ' MB, of ' + credits.length + ' assets';
}
EOF
osascript -l JavaScript "$TMP/list.js" "$TMP" "$ROOT" || die "couldn't make the lists"
say "wrote tools/assets.txt and ASSETS.md"
