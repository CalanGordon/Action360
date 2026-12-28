# Assets

## The map

The map is a real place, the block round 4111 Boulder Highway in Las Vegas, made by the build from open surveys of
it (`tools/map`, `tools/bake_city.c`). No business's name, sign or logo is in the game: the shapes are the place's,
the names are not.

- **Streets and building outlines:** © [OpenStreetMap](https://www.openstreetmap.org/copyright) contributors, under
  the [Open Database License](https://opendatacommons.org/licenses/odbl/1-0/). `tools/map/osm.json.gz` is that data
  as OpenStreetMap gave it, fetched by `mac/map.sh`.
- **The heights of the ground, the buildings and the trees:** the U.S. Geological Survey's 3D Elevation Program, a
  laser scan from the air (`NV_ClarkCo_2_B22`, flown in 2022). Public domain.
- **The mountains on the skyline:** the same program's elevation model of the land for 72 km round. Public
  domain.
- **The colours of the ground and the roofs:** the U.S. Department of Agriculture's National Agriculture Imagery
  Program, photographs from the air, served by the U.S. Geological Survey. Public domain.

## Textures, models and the sky

The textures, models and sky below are other people's work, published by [Poly Haven](https://polyhaven.com)
under [CC0 1.0](https://creativecommons.org/publicdomain/zero/1.0/): public domain, free for any use, no credit
asked. They are credited here all the same. The build fetches them (`tools/assets.txt`) and builds them into the
game; none of their files is kept in this repository.

This file is written by `mac/assets.sh` from `tools/assets.want`.

| Asset | Kind | By | Fetched |
|---|---|---|---|
| [Asphalt 02](https://polyhaven.com/a/asphalt_02) | texture | Rob Tuytel | 2.2 MB |
| [Brushed Concrete ](https://polyhaven.com/a/brushed_concrete) | texture | Dario Barresi, Dimitrios Savva | 2.4 MB |
| [Gravelly Sand](https://polyhaven.com/a/gravelly_sand) | texture | Dario Barresi | 3.1 MB |
| [Dry Ground Rocks](https://polyhaven.com/a/dry_ground_rocks) | texture | Rob Tuytel | 2.2 MB |
| [Gravel Floor 02](https://polyhaven.com/a/gravel_floor_02) | texture | Jenelle van Heerden, Dimitrios Savva | 3.7 MB |
| [Withered Grass](https://polyhaven.com/a/withered_grass) | texture | Charlotte Baglioni | 3.5 MB |
| [Leafy Grass](https://polyhaven.com/a/leafy_grass) | texture | Charlotte Baglioni | 3.5 MB |
| [Burned Ground 01](https://polyhaven.com/a/burned_ground_01) | texture | Rob Tuytel | 1.6 MB |
| [White Stucco](https://polyhaven.com/a/white_stucco) | texture | Amal Kumar | 1.7 MB |
| [Clay Roof Tiles 02](https://polyhaven.com/a/clay_roof_tiles_02) | texture | Amal Kumar | 2.3 MB |
| [Clay Roof Tiles 03](https://polyhaven.com/a/clay_roof_tiles_03) | texture | Amal Kumar | 2.4 MB |
| [Concrete Block Wall](https://polyhaven.com/a/concrete_block_wall) | texture | Charlotte Baglioni | 2.4 MB |
| [Painted Metal Shutter](https://polyhaven.com/a/painted_metal_shutter) | texture | Dario Barresi, Rico Cilliers, Charlotte Baglioni | 1.9 MB |
| [Dark Wooden Planks](https://polyhaven.com/a/dark_wooden_planks) | texture | Amal Kumar | 2.0 MB |
| [Beige Wall 001](https://polyhaven.com/a/beige_wall_001) | texture | Dimitrios Savva, Rico Cilliers | 0.3 MB |
| [Oriented Strand Board](https://polyhaven.com/a/oriented_strand_board) | texture | Dimitrios Savva | 2.9 MB |
| [Green Metal Rust](https://polyhaven.com/a/green_metal_rust) | texture | Rob Tuytel | 0.4 MB |
| [Rusty Metal 02](https://polyhaven.com/a/rusty_metal_02) | texture | Rob Tuytel | 1.1 MB |
| [Street Lamp 01](https://polyhaven.com/a/street_lamp_01) | model | Josh Dean | 1.4 MB |
| [Street Lamp 02](https://polyhaven.com/a/street_lamp_02) | model | Josh Dean | 1.2 MB |
| [Fire Hydrant](https://polyhaven.com/a/fire_hydrant) | model | Gonçalo Felício | 4.0 MB |
| [Metal Trash Can](https://polyhaven.com/a/metal_trash_can) | model | GurJas Studios | 3.5 MB |
| [Concrete Road Barrier](https://polyhaven.com/a/concrete_road_barrier) | model | Amal Kumar | 3.0 MB |
| [Concrete Road Barrier 02](https://polyhaven.com/a/concrete_road_barrier_02) | model | Amal Kumar | 2.1 MB |
| [Covered Car](https://polyhaven.com/a/covered_car) | model | MP | 1.5 MB |
| [Old Tyre](https://polyhaven.com/a/old_tyre) | model | MP | 1.4 MB |
| [Utility Box 01](https://polyhaven.com/a/utility_box_01) | model | James Ray Cock | 1.2 MB |
| [Utility Box 02](https://polyhaven.com/a/utility_box_02) | model | James Ray Cock | 1.2 MB |
| [Exterior Aircon Unit](https://polyhaven.com/a/exterior_aircon_unit) | model | Monsta3D | 5.0 MB |
| [Water Manhole Cover](https://polyhaven.com/a/water_manhole_cover) | model | Raunox | 1.6 MB |
| [Trashbag](https://polyhaven.com/a/trashbag) | model | Benny Weimer | 1.0 MB |
| [Cardboard Box 01](https://polyhaven.com/a/cardboard_box_01) | model | Rahul Chaudhary | 1.7 MB |
| [Barrel_01](https://polyhaven.com/a/Barrel_01) | model | Jorge Camacho | 0.4 MB |
| [Barrel 02](https://polyhaven.com/a/Barrel_02) | model | Jorge Camacho | 0.2 MB |
| [Barrel 03](https://polyhaven.com/a/barrel_03) | model | Serhii Khromov | 0.3 MB |
| [Propane Tank](https://polyhaven.com/a/propane_tank) | model | Slinc | 1.5 MB |
| [Plastic Crate 02](https://polyhaven.com/a/plastic_crate_02) | model | Fabi_G | 1.2 MB |
| [Wooden Crate 02](https://polyhaven.com/a/wooden_crate_02) | model | James Ray Cock, Jurita Burger | 1.4 MB |
| [Metal Jerrycan Green](https://polyhaven.com/a/metal_jerrycan_green) | model | Ulan Cabanilla | 1.5 MB |
| [Old Military Crate](https://polyhaven.com/a/old_military_crate) | model | Jack Mavar | 1.7 MB |
| [Ammo Box](https://polyhaven.com/a/ammo_box) | model | DanKit | 0.8 MB |
| [Planter Box 01](https://polyhaven.com/a/planter_box_01) | model | James Ray Cock | 1.5 MB |
| [Potted Plant 04](https://polyhaven.com/a/potted_plant_04) | model | James Ray Cock | 1.6 MB |
| [Cement Bag](https://polyhaven.com/a/cement_bag) | model | PierreB3D | 1.0 MB |
| [Can Rusted](https://polyhaven.com/a/can_rusted) | model | Rahul Chaudhary | 1.4 MB |
| [Garden Gnome](https://polyhaven.com/a/garden_gnome) | model | Bhargav Kubal | 1.8 MB |
| [Wet Floor Sign 01](https://polyhaven.com/a/WetFloorSign_01) | model | Fran Calvente | 0.1 MB |
| [Football](https://polyhaven.com/a/football) | model | Amal Kumar | 1.7 MB |
| [Rusted Wheel Rim 01](https://polyhaven.com/a/rusted_wheel_rim_01) | model | John Hutcheson | 1.9 MB |
| [Wooden Picnic Table](https://polyhaven.com/a/wooden_picnic_table) | model | Ulan Cabanilla | 2.7 MB |
| [Painted Wooden Bench](https://polyhaven.com/a/painted_wooden_bench) | model | Kirill Sannikov | 1.3 MB |
| [Ladder Sectioned 01](https://polyhaven.com/a/ladder_sectioned_01) | model | MP | 1.7 MB |
| [Portable Generator](https://polyhaven.com/a/portable_generator) | model | James Ray Cock | 2.4 MB |
| [Plastic Bottle Gallon](https://polyhaven.com/a/plastic_bottle_gallon) | model | Rahul Chaudhary | 1.0 MB |
| [Power Box 01](https://polyhaven.com/a/power_box_01) | model | Rico Cilliers, Yann Kervran | 1.8 MB |
| [Hand Truck](https://polyhaven.com/a/hand_truck) | model | Mutanzom3D | 2.2 MB |
| [Namaqualand Boulder 02](https://polyhaven.com/a/namaqualand_boulder_02) | model | Greg Zaal, Rico Cilliers | 4.1 MB |
| [Namaqualand Boulder 03](https://polyhaven.com/a/namaqualand_boulder_03) | model | Jenelle van Heerden, Dario Barresi | 3.0 MB |
| [Namaqualand Boulder 05](https://polyhaven.com/a/namaqualand_boulder_05) | model | Jenelle van Heerden, Dario Barresi | 3.8 MB |
| [Namaqualand Boulders 01](https://polyhaven.com/a/namaqualand_boulders_01) | model | Greg Zaal, Jenelle van Heerden | 2.8 MB |
| [Namaqualand Rocks 01](https://polyhaven.com/a/namaqualand_rocks_01) | model | Greg Zaal, Jenelle van Heerden | 3.8 MB |
| [Namaqualand Stones 01](https://polyhaven.com/a/namaqualand_stones_01) | model | Greg Zaal, Jenelle van Heerden | 3.3 MB |
| [Wild Rooibos Bush](https://polyhaven.com/a/wild_rooibos_bush) | model | James Ray Cock, Jenelle van Heerden | 2.0 MB |
| [Quiver Tree 01](https://polyhaven.com/a/quiver_tree_01) | model | James Ray Cock, Dario Barresi, Rico Cilliers | 7.3 MB |
| [Quiver Tree 02](https://polyhaven.com/a/quiver_tree_02) | model | Dario Barresi, Rico Cilliers | 3.6 MB |
| [Dead Quiver Branch 01](https://polyhaven.com/a/dead_quiver_branch_01) | model | Greg Zaal, Jenelle van Heerden | 2.0 MB |
| [Dead Quiver Branch 02](https://polyhaven.com/a/dead_quiver_branch_02) | model | Greg Zaal, Jenelle van Heerden | 1.6 MB |
| [Dead Quiver Trunk](https://polyhaven.com/a/dead_quiver_trunk) | model | James Ray Cock, Dario Barresi, Rico Cilliers | 1.7 MB |
| [Crystalline Iceplant](https://polyhaven.com/a/crystalline_iceplant) | model | James Ray Cock, Jenelle van Heerden | 1.7 MB |
| [Shrub 02](https://polyhaven.com/a/shrub_02) | model | Rico Cilliers | 1.6 MB |
| [Shrub 03](https://polyhaven.com/a/shrub_03) | model | Rico Cilliers | 1.2 MB |
| [Shrub 04](https://polyhaven.com/a/shrub_04) | model | Rico Cilliers | 1.5 MB |
| [Dry Branches Medium 01](https://polyhaven.com/a/dry_branches_medium_01) | model | Rico Cilliers | 2.3 MB |
| [Weed Plant 02](https://polyhaven.com/a/weed_plant_02) | model | Rob Tuytel, Rico Cilliers | 1.4 MB |
| [Grass Bermuda 01](https://polyhaven.com/a/grass_bermuda_01) | model | Rico Cilliers | 0.9 MB |
| [Flower Gazania](https://polyhaven.com/a/flower_gazania) | model | James Ray Cock, Jenelle van Heerden | 2.1 MB |
| [Tree Small 02](https://polyhaven.com/a/tree_small_02) | model | Rico Cilliers | 94.7 MB |
| [Island Tree 02](https://polyhaven.com/a/island_tree_02) | model | Rob Tuytel, Rico Cilliers | 42.4 MB |
| [Kloofendal 48d Partly Cloudy (Pure Sky)](https://polyhaven.com/a/kloofendal_48d_partly_cloudy_puresky) | sky | Greg Zaal, Jarod Guest | 21.1 MB |
