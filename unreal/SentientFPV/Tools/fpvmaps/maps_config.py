"""Per-map look: terrain layers, lighting, atmosphere, post. Plain data, tweak freely and re-run."""

MAPS = {
    "Alpine": {
        "data": "alpine.json",
        "tiles": 8,
        "terrain": {
            "A": "leafy_grass", "B": "forest_ground_04", "C": "quarry_wall", "D": "snow_02",
            "scalars": {"A_Tile": 350, "B_Tile": 450, "C_Tile": 1600, "D_Tile": 800,
                        "B_Low": 0.42, "B_High": 0.62, "B_Amount": 0.85,
                        "C_SlopeStart": 0.12, "C_SlopeEnd": 0.22, "C_SlopeNoise": 0.10,
                        "D_HeightStart": 52000, "D_HeightBlend": 6000, "D_HeightNoise": 9000, "D_SlopeMax": 0.40,
                        "MacroStrength": 0.16, "StrataStrength": 0.0},
            "vectors": {"A_Tint": (0.95, 1.0, 0.85), "B_Tint": (0.9, 0.85, 0.8), "C_Tint": (0.85, 0.85, 0.85),
                        "D_Tint": (1.0, 1.0, 1.0)},
        },
        "arch_texture": "quarry_wall",
        "water": {"color": (0.012, 0.04, 0.05)},
        "sun": {"pitch": -9.0, "yaw": 25.0, "lux": 10.0, "temperature": 4600.0, "source_angle": 0.7,
                "volumetric": 1.6},
        "sky": {"skylight": 1.0, "mie_scale": 0.006, "mie_anisotropy": 0.8},
        "fog": {"density": 0.010, "falloff": 0.22, "start_m": 60, "volumetric": True, "scattering": 0.75,
                "extinction": 0.6, "albedo": (255, 240, 225), "z_m": 0.0},
        "clouds": {"bottom_km": 3.5, "height_km": 8.0},
        "post": {"exposure_bias": 0.3, "bloom": 0.7, "saturation": 1.08, "contrast": 1.04, "white_temp": 6300,
                 "vignette": 0.35, "tint": (1.0, 0.98, 0.95), "motion_blur": 0.15},
    },
    "Canyon": {
        "data": "canyon.json",
        "tiles": 8,
        "terrain": {
            "A": "red_sand", "B": "cracked_red_ground", "C": "sandstone_cracks", "D": "cracked_red_ground",
            "scalars": {"A_Tile": 450, "B_Tile": 550, "C_Tile": 1800, "D_Tile": 700,
                        "B_Low": 0.40, "B_High": 0.60, "B_Amount": 0.75,
                        "C_SlopeStart": 0.09, "C_SlopeEnd": 0.18, "C_SlopeNoise": 0.08,
                        "D_HeightStart": 9000, "D_HeightBlend": 2500, "D_HeightNoise": 3000, "D_SlopeMax": 0.30,
                        "MacroStrength": 0.14, "StrataStrength": 0.55, "StrataFreq": 0.0105},
            "vectors": {"A_Tint": (1.0, 0.82, 0.70), "B_Tint": (0.95, 0.78, 0.66), "C_Tint": (1.05, 0.66, 0.48),
                        "D_Tint": (1.05, 0.85, 0.72), "StrataTint": (0.75, 0.42, 0.32)},
        },
        "arch_texture": "sandstone_cracks",
        "arch_tint": (1.05, 0.66, 0.48),
        "water": None,
        "sun": {"pitch": -4.0, "yaw": -105.0, "lux": 10.0, "temperature": 3900.0, "source_angle": 0.6,
                "volumetric": 2.0},
        "sky": {"skylight": 1.0, "mie_scale": 0.012, "mie_anisotropy": 0.85},
        "fog": {"density": 0.018, "falloff": 0.35, "start_m": 40, "volumetric": True, "scattering": 0.7,
                "extinction": 0.8, "albedo": (255, 214, 175), "z_m": 0.0},
        "clouds": {"bottom_km": 4.5, "height_km": 6.0},
        "post": {"exposure_bias": 0.6, "bloom": 0.85, "saturation": 1.12, "contrast": 1.06, "white_temp": 5800,
                 "vignette": 0.4, "tint": (1.0, 0.96, 0.92), "motion_blur": 0.15},
    },
    "Bando": {
        "data": "bando.json",
        "tiles": 4,
        "terrain": {
            "A": "leafy_grass", "B": "rubble", "C": "quarry_wall", "D": "concrete_moss",
            "scalars": {"A_Tile": 350, "B_Tile": 400, "C_Tile": 1400, "D_Tile": 500,
                        "B_Low": 0.38, "B_High": 0.55, "B_Amount": 0.9,
                        "C_SlopeStart": 0.14, "C_SlopeEnd": 0.24,
                        "D_HeightStart": 10000000, "MacroStrength": 0.18, "StrataStrength": 0.0},
            "vectors": {"A_Tint": (0.85, 0.9, 0.78), "B_Tint": (0.85, 0.85, 0.85)},
        },
        "water": None,
        "sun": {"pitch": -32.0, "yaw": 140.0, "lux": 6.0, "temperature": 6800.0, "source_angle": 6.0,
                "volumetric": 2.5},
        "sky": {"skylight": 1.5, "mie_scale": 0.008, "mie_anisotropy": 0.6},
        "fog": {"density": 0.028, "falloff": 0.25, "start_m": 15, "volumetric": True, "scattering": 0.5,
                "extinction": 1.2, "albedo": (200, 205, 210), "z_m": 0.0},
        "clouds": {"bottom_km": 1.2, "height_km": 4.0},
        "post": {"exposure_bias": 0.2, "bloom": 0.5, "saturation": 0.82, "contrast": 1.12, "white_temp": 7200,
                 "vignette": 0.5, "tint": (0.95, 0.98, 1.0), "motion_blur": 0.15},
        # building block materials: texture set -> (tile cm, tint, moss amount, metallic scale, dirt amount)
        "kit": {
            "concrete_wall_008": (350, (0.85, 0.85, 0.82), 0.55, 0.0, 0.8),
            "painted_concrete": (400, (1.0, 1.0, 1.0), 0.45, 0.0, 0.6),
            "damaged_concrete_floor": (450, (0.9, 0.9, 0.9), 0.65, 0.0, 0.0),
            "rusty_metal_02": (250, (1.0, 1.0, 1.0), 0.15, 1.0, 0.5),
            "rusty_corrugated_iron": (300, (1.0, 1.0, 1.0), 0.2, 1.0, 0.3),
            "metal_grate_rusty": (150, (1.0, 1.0, 1.0), 0.05, 1.0, 0.0),
        },
        "moss_texture": "concrete_moss",
    },
    "Coast": {
        "data": "coast.json",
        "tiles": 8,
        "terrain": {
            "A": "coast_sand_01", "B": "coast_sand_rocks_02", "C": "seaside_rock", "D": "leafy_grass",
            "scalars": {"A_Tile": 450, "B_Tile": 500, "C_Tile": 1400, "D_Tile": 380,
                        "B_Low": 0.45, "B_High": 0.62, "B_Amount": 0.6,
                        "C_SlopeStart": 0.16, "C_SlopeEnd": 0.27, "C_SlopeNoise": 0.10,
                        "D_HeightStart": 450, "D_HeightBlend": 350, "D_HeightNoise": 500, "D_SlopeMax": 0.32,
                        "MacroStrength": 0.14, "StrataStrength": 0.25, "StrataFreq": 0.006},
            "vectors": {"A_Tint": (1.08, 1.02, 0.9), "B_Tint": (1.0, 0.98, 0.9), "C_Tint": (1.15, 1.08, 0.98),
                        "D_Tint": (0.95, 1.08, 0.7), "StrataTint": (0.85, 0.78, 0.7)},
        },
        "arch_texture": "seaside_rock",
        "arch_tint": (1.15, 1.08, 0.98),
        "water": {"color": (0.004, 0.06, 0.075)},
        "sun": {"pitch": -38.0, "yaw": -60.0, "lux": 10.0, "temperature": 5600.0, "source_angle": 0.55,
                "volumetric": 1.0},
        "sky": {"skylight": 1.0, "mie_scale": 0.004, "mie_anisotropy": 0.8},
        "fog": {"density": 0.006, "falloff": 0.18, "start_m": 120, "volumetric": True, "scattering": 0.6,
                "extinction": 0.4, "albedo": (230, 240, 255), "z_m": 0.0},
        "clouds": {"bottom_km": 1.8, "height_km": 3.0},
        "post": {"exposure_bias": 0.0, "bloom": 0.6, "saturation": 1.12, "contrast": 1.05, "white_temp": 6600,
                 "vignette": 0.3, "tint": (1.0, 1.0, 1.0), "motion_blur": 0.15},
    },
    "Autumn": {
        "data": "autumn.json",
        "tiles": 8,
        "terrain": {
            "A": "forest_leaves_04", "B": "brown_mud_leaves_01", "C": "mossy_rock", "D": "forest_leaves_04",
            "scalars": {"A_Tile": 380, "B_Tile": 450, "C_Tile": 1200, "D_Tile": 380,
                        "B_Low": 0.40, "B_High": 0.60, "B_Amount": 0.8,
                        "C_SlopeStart": 0.13, "C_SlopeEnd": 0.23, "C_SlopeNoise": 0.12,
                        "D_HeightStart": 10000000, "MacroStrength": 0.18, "StrataStrength": 0.0},
            "vectors": {"A_Tint": (1.05, 0.92, 0.8), "B_Tint": (0.95, 0.88, 0.8), "C_Tint": (0.9, 0.92, 0.85)},
        },
        "arch_texture": "mossy_rock",
        "water": {"color": (0.01, 0.03, 0.025)},
        "sun": {"pitch": -13.0, "yaw": -150.0, "lux": 8.0, "temperature": 4700.0, "source_angle": 0.7,
                "volumetric": 2.4},
        "sky": {"skylight": 1.1, "mie_scale": 0.010, "mie_anisotropy": 0.85},
        "fog": {"density": 0.035, "falloff": 0.55, "start_m": 10, "volumetric": True, "scattering": 0.8,
                "extinction": 0.9, "albedo": (255, 238, 215), "z_m": 0.0},
        "clouds": {"bottom_km": 2.5, "height_km": 4.0},
        "post": {"exposure_bias": 0.35, "bloom": 0.8, "saturation": 1.15, "contrast": 1.04, "white_temp": 6100,
                 "vignette": 0.4, "tint": (1.0, 0.97, 0.92), "motion_blur": 0.15},
        # stone bridges: texture set -> (tile cm, tint, moss amount, metallic scale, dirt amount)
        "kit": {
            "old_stone_wall": (420, (0.95, 0.92, 0.88), 0.55, 0.0, 0.6),
            "mossy_stone_wall": (380, (0.95, 0.95, 0.9), 0.35, 0.0, 0.4),
        },
        "moss_texture": "concrete_moss",
    },
    "Snow": {
        "data": "snow.json",
        "tiles": 8,
        "terrain": {
            "A": "snow_02", "B": "snow_03", "C": "quarry_wall", "D": "snow_02",
            "scalars": {"A_Tile": 700, "B_Tile": 600, "C_Tile": 1600, "D_Tile": 700,
                        "B_Low": 0.50, "B_High": 0.68, "B_Amount": 0.55,
                        "C_SlopeStart": 0.30, "C_SlopeEnd": 0.42, "C_SlopeNoise": 0.14,
                        "D_HeightStart": 10000000, "MacroStrength": 0.10, "StrataStrength": 0.0},
            "vectors": {"A_Tint": (1.0, 1.0, 1.0), "B_Tint": (0.95, 0.97, 1.0), "C_Tint": (0.6, 0.62, 0.66)},
        },
        "arch_texture": "quarry_wall",
        "water": {"color": (0.30, 0.42, 0.48)},  # the frozen lake
        "sun": {"pitch": -3.0, "yaw": 15.0, "lux": 9.0, "temperature": 2900.0, "source_angle": 0.8,
                "volumetric": 1.8},
        "sky": {"skylight": 1.3, "mie_scale": 0.006, "mie_anisotropy": 0.85},
        "fog": {"density": 0.010, "falloff": 0.16, "start_m": 80, "volumetric": True, "scattering": 0.7,
                "extinction": 0.6, "albedo": (215, 225, 255), "z_m": 120.0},
        "clouds": {"bottom_km": 4.0, "height_km": 5.0},
        "post": {"exposure_bias": 0.4, "bloom": 0.75, "saturation": 1.1, "contrast": 1.06, "white_temp": 5600,
                 "vignette": 0.4, "tint": (0.97, 0.98, 1.03), "motion_blur": 0.15},
        "kit": {
            "rusty_metal_02": (250, (0.9, 0.9, 0.92), 0.0, 1.0, 0.3),
            "rusty_painted_metal": (220, (1.0, 1.0, 1.0), 0.0, 0.8, 0.2),
            "painted_concrete": (400, (0.95, 0.95, 0.97), 0.0, 0.0, 0.5),
            "rusty_corrugated_iron": (300, (1.0, 1.0, 1.0), 0.0, 1.0, 0.2),
        },
    },
    "City": {
        "data": "city.json",
        "tiles": 4,
        "terrain": {
            "A": "asphalt_02", "B": "damaged_concrete_floor", "C": "concrete_wall_008", "D": "leafy_grass",
            "scalars": {"A_Tile": 500, "B_Tile": 450, "C_Tile": 1200, "D_Tile": 400,
                        "B_Low": 0.48, "B_High": 0.64, "B_Amount": 0.5,
                        "C_SlopeStart": 0.18, "C_SlopeEnd": 0.30,
                        "D_HeightStart": 300, "D_HeightBlend": 300, "D_HeightNoise": 300, "D_SlopeMax": 0.40,
                        "MacroStrength": 0.12, "StrataStrength": 0.0},
            "vectors": {"A_Tint": (0.8, 0.8, 0.82), "B_Tint": (0.85, 0.85, 0.85), "D_Tint": (0.6, 0.7, 0.55)},
        },
        "water": None,
        "sun": {"pitch": -1.5, "yaw": 160.0, "lux": 1.5, "temperature": 9000.0, "source_angle": 1.0,
                "volumetric": 1.0},
        "sky": {"skylight": 0.7, "mie_scale": 0.010, "mie_anisotropy": 0.7},
        "fog": {"density": 0.020, "falloff": 0.20, "start_m": 30, "volumetric": True, "scattering": 0.6,
                "extinction": 0.8, "albedo": (120, 130, 160), "z_m": 0.0},
        "clouds": {"bottom_km": 1.6, "height_km": 3.0},
        "post": {"exposure_bias": 0.6, "bloom": 1.1, "saturation": 1.08, "contrast": 1.1, "white_temp": 5800,
                 "vignette": 0.5, "tint": (0.96, 0.98, 1.04), "motion_blur": 0.15},
        "kit": {
            "concrete_tile_facade": (600, (0.9, 0.9, 0.92), 0.0, 0.0, 0.5),
            "dark_brick_wall": (350, (1.0, 1.0, 1.0), 0.0, 0.0, 0.4),
            "rectangular_facade_tiles": (500, (0.95, 0.95, 0.95), 0.0, 0.0, 0.4),
            "painted_concrete": (400, (0.8, 0.8, 0.82), 0.0, 0.0, 0.6),
            "concrete_wall_008": (350, (0.8, 0.8, 0.8), 0.0, 0.0, 0.8),
            "rusty_metal_02": (250, (0.8, 0.8, 0.8), 0.0, 1.0, 0.3),
            "metal_grate_rusty": (150, (1.0, 1.0, 1.0), 0.0, 1.0, 0.0),
            "rusty_painted_metal": (200, (1.25, 0.95, 0.35), 0.0, 0.7, 0.2),  # the crane, tinted safety yellow
        },
        # emissive kit materials: id -> (rgb, intensity)
        "glow": {
            "win_warm": ((1.0, 0.62, 0.28), 9.0),
            "win_cool": ((0.75, 0.85, 1.0), 7.0),
            "win_blue": ((0.25, 0.45, 1.0), 9.0),
            "win_pink": ((1.0, 0.35, 0.6), 9.0),
            "shop": ((1.0, 0.8, 0.55), 12.0),
            "neon_pink": ((1.0, 0.1, 0.55), 35.0),
            "neon_cyan": ((0.1, 0.9, 1.0), 35.0),
            "aviation": ((1.0, 0.05, 0.02), 60.0),
        },
    },
    "LosAngeles": {
        # real city from open data (Tools/mapgen/realcity.py + cities/losangeles.py): USGS 3DEP + OpenStreetMap
        "data": "losangeles.json",
        "tiles": 8,
        "terrain": {   # vertex-coloured: A urban, B parks (and dry hills via DryTint), C slopes, D beach
            "A": "aerial_asphalt_01", "B": "leafy_grass", "C": "dry_ground_rocks", "D": "coast_sand_01",
            "scalars": {"A_Tile": 1800, "B_Tile": 420, "C_Tile": 900, "D_Tile": 650, "B_Amount": 1.0,
                        "C_SlopeStart": 0.24, "C_SlopeEnd": 0.38, "C_SlopeNoise": 0.10, "EdgeNoise": 0.4,
                        "MacroStrength": 0.12, "StrataStrength": 0.0},
            "vectors": {"A_Tint": (0.92, 0.9, 0.86), "B_Tint": (0.82, 0.95, 0.66), "C_Tint": (1.0, 0.9, 0.76),
                        "D_Tint": (1.02, 0.96, 0.86), "DryTint": (1.25, 0.98, 0.62)},
        },
        "water": {"color": (0.02, 0.075, 0.095)},
        # late-afternoon sun low in the WSW over the Pacific, warm smoggy haze
        "sun": {"pitch": -8.0, "yaw": -15.0, "lux": 9.0, "temperature": 3500.0, "source_angle": 0.6,
                "volumetric": 1.6},
        "sky": {"skylight": 1.1, "mie_scale": 0.02, "mie_anisotropy": 0.8},
        "fog": {"density": 0.022, "falloff": 0.12, "start_m": 150, "volumetric": True, "scattering": 0.75,
                "extinction": 0.5, "albedo": (255, 214, 170), "z_m": 0.0},
        "clouds": {"bottom_km": 3.0, "height_km": 2.0},
        "post": {"exposure_bias": 0.4, "bloom": 0.8, "saturation": 1.06, "contrast": 1.05, "white_temp": 6000,
                 "vignette": 0.35, "tint": (1.02, 0.98, 0.93), "motion_blur": 0.15},
        # (tile cm, tint, moss, metallic, dirt); "set@variant" reuses a Poly Haven set with another tint
        "kit": {
            "white_stucco": (300, (1.0, 1.0, 0.98), 0.0, 0.0, 0.25),
            "white_stucco@cream": (300, (1.02, 0.95, 0.82), 0.0, 0.0, 0.25),
            "white_stucco@peach": (300, (1.05, 0.86, 0.74), 0.0, 0.0, 0.25),
            "white_stucco@bright": (250, (1.12, 1.12, 1.1), 0.0, 0.0, 0.1),
            "beige_wall_001": (350, (1.0, 1.0, 1.0), 0.0, 0.0, 0.3),
            "beige_wall_001@sand": (350, (1.0, 0.9, 0.75), 0.0, 0.0, 0.3),
            "clay_roof_tiles": (220, (1.0, 0.88, 0.82), 0.0, 0.0, 0.2),
            "painted_concrete": (400, (0.95, 0.94, 0.9), 0.0, 0.0, 0.4),
            "painted_concrete@grey": (400, (0.75, 0.76, 0.78), 0.0, 0.0, 0.5),
            "painted_concrete@unit": (150, (0.8, 0.82, 0.85), 0.0, 0.3, 0.3),
            "painted_concrete@insul": (60, (0.75, 0.85, 0.95), 0.0, 0.0, 0.0),
            "painted_concrete@pierwood": (200, (0.62, 0.48, 0.36), 0.0, 0.0, 0.5),
            "painted_concrete@white": (400, (1.1, 1.1, 1.1), 0.0, 0.0, 0.1),
            "painted_concrete@sign": (300, (1.15, 1.15, 1.15), 0.0, 0.0, 0.15),
            "concrete_tile_facade": (600, (0.95, 0.93, 0.9), 0.0, 0.0, 0.4),
            "dark_brick_wall": (350, (1.0, 0.95, 0.9), 0.0, 0.0, 0.4),
            "concrete_panels": (500, (0.92, 0.92, 0.92), 0.0, 0.0, 0.3),
            "concrete_panels@warm": (500, (1.0, 0.93, 0.82), 0.0, 0.0, 0.4),
            "concrete_panels@trim": (300, (1.05, 1.05, 1.05), 0.0, 0.0, 0.2),
            "rectangular_facade_tiles": (500, (0.95, 0.97, 1.0), 0.0, 0.0, 0.3),
            "metal_plate@glass": (400, (0.32, 0.42, 0.55), 0.0, 1.0, 0.0),
            "metal_plate@helipad": (300, (0.25, 0.25, 0.27), 0.0, 1.0, 0.2),
            "metal_plate@ink": (100, (0.05, 0.05, 0.06), 0.0, 0.5, 0.0),
            "metal_plate@dome": (250, (0.32, 0.38, 0.34), 0.0, 1.0, 0.1),
            "concrete_wall_008": (350, (0.85, 0.85, 0.85), 0.0, 0.0, 0.6),
            "concrete_wall_008@barrier": (300, (0.95, 0.94, 0.9), 0.0, 0.0, 0.4),
            "concrete_wall_008@channel": (600, (0.9, 0.88, 0.84), 0.0, 0.0, 0.5),
            "concrete_wall_008@piling": (200, (0.6, 0.58, 0.55), 0.0, 0.0, 0.8),
            "asphalt_02": (500, (0.75, 0.75, 0.77), 0.0, 0.0, 0.2),
            "asphalt_02@fwy": (500, (0.85, 0.84, 0.82), 0.0, 0.0, 0.2),
            "rusty_metal_02@steel": (200, (0.6, 0.62, 0.66), 0.0, 1.0, 0.0),
            "rusty_metal_02@cable": (100, (0.15, 0.15, 0.16), 0.0, 1.0, 0.0),
            "rusty_metal_02@ride": (200, (1.1, 1.1, 1.15), 0.0, 1.0, 0.0),
        },
        # emissives stay subtle in daylight and read at dusk
        "glow": {
            "win_warm": ((1.0, 0.7, 0.4), 2.5),
            "win_cool": ((0.75, 0.85, 1.0), 2.0),
            "lamp": ((1.0, 0.78, 0.5), 6.0),
            "crown": ((1.0, 0.92, 0.8), 5.0),
            "aviation": ((1.0, 0.05, 0.02), 25.0),
            "neon_cyan": ((0.1, 0.9, 1.0), 10.0),
            "neon_pink": ((1.0, 0.15, 0.6), 10.0),
        },
        "palm": {"bark": "palm_tree_bark", "leaf": "leafy_grass", "bark_tint": (0.9, 0.82, 0.7),
                 "leaf_tint": (0.55, 0.75, 0.38), "cull_m": 2500},
    },
}

# ----------------------------------------------------------------------------- OSM city maps
# NewYork, Jakarta, Singapore, Tokyo, Seattle (Tools/mapgen/osmcity.py + osmcities.py). Layouts use the same
# real-city format as LosAngeles (fpvmaps/realcity.py); building / structure materials are "texture@id" kit keys.
# id -> (texture set, tile cm, tint, moss, metallic, dirt)
_OSM_MATS = {
    "fac_glass": ("metal_plate", 400, (0.30, 0.40, 0.52), 0.0, 1.0, 0.0),
    "fac_glass2": ("metal_plate", 400, (0.45, 0.52, 0.56), 0.0, 0.9, 0.05),
    "fac_stone": ("concrete_tile_facade", 600, (0.95, 0.88, 0.76), 0.0, 0.0, 0.4),
    "fac_concrete": ("concrete_panels", 500, (0.85, 0.85, 0.84), 0.0, 0.0, 0.4),
    "fac_brick": ("dark_brick_wall", 350, (1.05, 0.85, 0.75), 0.0, 0.0, 0.3),
    "fac_brick2": ("dark_brick_wall", 350, (0.78, 0.68, 0.62), 0.0, 0.0, 0.4),
    "fac_white": ("white_stucco", 300, (1.04, 1.04, 1.02), 0.0, 0.0, 0.25),
    "fac_beige": ("beige_wall_001", 350, (1.0, 0.94, 0.84), 0.0, 0.0, 0.3),
    "fac_panel": ("rectangular_facade_tiles", 500, (0.95, 0.97, 1.0), 0.0, 0.0, 0.3),
    "roof_clay": ("clay_roof_tiles", 220, (1.0, 0.78, 0.66), 0.0, 0.0, 0.25),
    "roof_grey": ("clay_roof_tiles", 220, (0.42, 0.44, 0.48), 0.0, 0.0, 0.25),
    "roof_tin": ("rusty_corrugated_iron", 250, (0.9, 0.86, 0.8), 0.0, 0.5, 0.3),
    "road": ("asphalt_02", 500, (0.72, 0.72, 0.74), 0.0, 0.0, 0.2),
    "rail": ("concrete_wall_008", 300, (0.5, 0.48, 0.45), 0.0, 0.0, 0.7),
    "deck": ("concrete_wall_008", 400, (0.85, 0.84, 0.8), 0.0, 0.0, 0.4),
    "pillar": ("concrete_wall_008", 300, (0.8, 0.8, 0.78), 0.0, 0.0, 0.6),
    "pier": ("painted_concrete", 200, (0.62, 0.48, 0.36), 0.0, 0.0, 0.5),
    "pole": ("rusty_metal_02", 100, (0.25, 0.25, 0.27), 0.0, 1.0, 0.0),
    "granite": ("old_stone_wall", 400, (0.78, 0.7, 0.62), 0.0, 0.0, 0.4),
    "verdigris": ("rusty_metal_02", 200, (0.35, 0.68, 0.58), 0.0, 0.6, 0.1),
    "steel_blue": ("rusty_painted_metal", 200, (0.45, 0.55, 0.72), 0.0, 0.8, 0.1),
    "steel_dark": ("rusty_metal_02", 200, (0.3, 0.3, 0.32), 0.0, 1.0, 0.0),
    "tank": ("painted_concrete", 120, (0.55, 0.42, 0.3), 0.0, 0.0, 0.6),
    "tank_roof": ("rusty_metal_02", 150, (0.25, 0.25, 0.25), 0.0, 1.0, 0.2),
    "hl_deck": ("painted_concrete", 250, (0.6, 0.6, 0.55), 0.0, 0.0, 0.5),
    "red_paint": ("painted_concrete", 300, (1.1, 0.22, 0.08), 0.0, 0.2, 0.15),
    "white_paint": ("painted_concrete", 300, (1.1, 1.1, 1.1), 0.0, 0.2, 0.1),
    "gold": ("rusty_metal_02", 150, (1.0, 0.78, 0.3), 0.0, 1.0, 0.0),
    "zebra": ("painted_concrete", 300, (1.2, 1.2, 1.2), 0.0, 0.0, 0.2),
    "white_steel": ("painted_concrete", 300, (1.08, 1.08, 1.08), 0.0, 0.3, 0.1),
    "stone_white": ("concrete_tile_facade", 500, (1.05, 1.03, 0.98), 0.0, 0.0, 0.2),
    "hull": ("painted_concrete", 300, (1.05, 1.05, 1.05), 0.0, 0.2, 0.15),
    "hull_green": ("painted_concrete", 300, (0.2, 0.45, 0.3), 0.0, 0.2, 0.2),
    "tree_trunk": ("rusty_painted_metal", 200, (0.45, 0.35, 0.5), 0.0, 0.6, 0.1),
    "wheel": ("painted_concrete", 200, (1.05, 1.05, 1.08), 0.0, 0.5, 0.0),
    "skydeck": ("painted_concrete", 300, (0.9, 0.9, 0.92), 0.0, 0.2, 0.1),
    "dome": ("metal_plate", 250, (0.5, 0.6, 0.65), 0.0, 0.8, 0.0),
    "palm_trunk": ("palm_tree_bark", 120, (0.9, 0.82, 0.7), 0.0, 0.0, 0.2),
    "frond": ("leafy_grass", 90, (0.55, 0.75, 0.38), 0.0, 0.0, 0.0),
    "fac_black": ("metal_plate", 400, (0.10, 0.10, 0.12), 0.0, 1.0, 0.0),
    "fac_wood": ("beige_wall_001", 300, (0.78, 0.74, 0.66), 0.0, 0.0, 0.35),
    "roof_dark": ("clay_roof_tiles", 220, (0.30, 0.31, 0.33), 0.0, 0.0, 0.3),
    "steel_green": ("rusty_painted_metal", 200, (0.32, 0.48, 0.40), 0.0, 0.7, 0.15),
    "rust": ("rusty_metal_02", 200, (0.75, 0.42, 0.26), 0.0, 0.9, 0.2),
}
OSM_CITY_KIT = {f"{t}@{k}": (tile, tint, moss, metal, dirt) for k, (t, tile, tint, moss, metal, dirt) in _OSM_MATS.items()}
# optional 6th kit element: RoughnessScale on the triplanar master (< 1 reads as wet)


def _osm_city(data, terrain, water, sun, sky, fog, clouds, post, glow, kit_scale=None, backdrop=None, rough=None):
    kit = dict(OSM_CITY_KIT)
    for k, tint in (kit_scale or {}).items():   # per-city tint overrides: id -> tint
        key = f"{_OSM_MATS[k][0]}@{k}"
        kit[key] = (kit[key][0], tint) + tuple(kit[key][2:])
    for k, r in (rough or {}).items():          # per-city roughness scale: id -> RoughnessScale
        key = f"{_OSM_MATS[k][0]}@{k}"
        kit[key] = tuple(kit[key][:5]) + (r,)
    cfg = {"data": data, "tiles": 8, "terrain": terrain, "water": water, "sun": sun, "sky": sky, "fog": fog,
           "clouds": clouds, "post": post, "kit": kit, "glow": glow,
           "palm": {"bark": "palm_tree_bark", "leaf": "leafy_grass", "bark_tint": (0.88, 0.8, 0.68),
                    "leaf_tint": (0.45, 0.72, 0.32), "cull_m": 2200}}
    if backdrop:
        cfg["backdrop"] = backdrop
    return cfg


def _osm_terrain(a_tint=(0.82, 0.82, 0.84), b_tint=(0.75, 0.92, 0.6), d_tint=(1.0, 0.95, 0.85)):
    # vertex-coloured: A pavement, B parks / grass, C slopes, D sand
    return {"A": "aerial_asphalt_01", "B": "leafy_grass", "C": "concrete_wall_008", "D": "coast_sand_01",
            "scalars": {"A_Tile": 1600, "B_Tile": 420, "C_Tile": 900, "D_Tile": 650, "B_Amount": 1.0,
                        "C_SlopeStart": 0.45, "C_SlopeEnd": 0.7, "C_SlopeNoise": 0.10, "EdgeNoise": 0.4,
                        "MacroStrength": 0.12, "StrataStrength": 0.0},
            "vectors": {"A_Tint": a_tint, "B_Tint": b_tint, "C_Tint": (0.8, 0.8, 0.8), "D_Tint": d_tint,
                        "DryTint": (0.85, 0.8, 0.7)}}


_GLOW_BASE = {
    "lamp": ((1.0, 0.75, 0.45), 10.0), "deck_light": ((1.0, 0.8, 0.5), 8.0), "aviation": ((1.0, 0.05, 0.02), 40.0),
    "win_warm": ((1.0, 0.62, 0.28), 6.0), "win_cool": ((0.75, 0.85, 1.0), 5.0),
}

MAPS.update({
    # blue hour over the harbour; the lamps, torch and aviation lights carry the scene
    "NewYork": _osm_city(
        "newyork.json", _osm_terrain(), {"color": (0.02, 0.06, 0.08)},
        {"pitch": -2.5, "yaw": -12.0, "lux": 2.5, "temperature": 7500.0, "source_angle": 1.0, "volumetric": 1.2},
        {"skylight": 0.9, "mie_scale": 0.012, "mie_anisotropy": 0.75},
        {"density": 0.018, "falloff": 0.15, "start_m": 120, "volumetric": True, "scattering": 0.65,
         "extinction": 0.6, "albedo": (150, 160, 190), "z_m": 0.0},
        {"bottom_km": 2.0, "height_km": 2.5},
        {"exposure_bias": 0.9, "bloom": 1.0, "saturation": 1.05, "contrast": 1.08, "white_temp": 6200,
         "vignette": 0.4, "tint": (0.97, 0.98, 1.04), "motion_blur": 0.15},
        dict(_GLOW_BASE, torch=((1.0, 0.7, 0.25), 30.0), neon_pink=((1.0, 0.1, 0.55), 30.0),
             neon_cyan=((0.1, 0.9, 1.0), 30.0), neon_yellow=((1.0, 0.85, 0.1), 26.0), neon_green=((0.2, 1.0, 0.3), 26.0),
             neon_red=((1.0, 0.1, 0.05), 30.0), neon_blue=((0.15, 0.3, 1.0), 30.0)),
        kit_scale={"road": (0.42, 0.42, 0.45)},   # darker asphalt so streets read against the pale sidewalk terrain
        rough={"road": 0.45, "deck": 0.6}),   # blue hour after rain: the lamps and Times Square reflect in the asphalt
    # hazy late afternoon, warm sun low in the west over the city
    "Jakarta": _osm_city(
        "jakarta.json", _osm_terrain(a_tint=(0.86, 0.84, 0.8), b_tint=(0.7, 0.95, 0.5)), {"color": (0.06, 0.08, 0.05)},
        {"pitch": -12.0, "yaw": 5.0, "lux": 8.0, "temperature": 3800.0, "source_angle": 0.8, "volumetric": 1.8},
        {"skylight": 1.0, "mie_scale": 0.03, "mie_anisotropy": 0.8},
        {"density": 0.03, "falloff": 0.12, "start_m": 100, "volumetric": True, "scattering": 0.8,
         "extinction": 0.6, "albedo": (255, 220, 175), "z_m": 0.0},
        {"bottom_km": 2.5, "height_km": 2.0},
        {"exposure_bias": 0.4, "bloom": 0.9, "saturation": 1.08, "contrast": 1.04, "white_temp": 6000,
         "vignette": 0.35, "tint": (1.03, 0.99, 0.92), "motion_blur": 0.15},
        dict(_GLOW_BASE, flame=((1.0, 0.75, 0.2), 20.0), pool=((0.2, 0.8, 1.0), 6.0)),
        kit_scale={"road": (0.42, 0.42, 0.45)},   # darker asphalt so the full street grid reads against the ground
        rough={"road": 0.45, "deck": 0.6}),       # wet asphalt, like NewYork
    # blue hour / early night by the bay
    "Singapore": _osm_city(
        "singapore.json", _osm_terrain(b_tint=(0.7, 0.95, 0.55)), {"color": (0.02, 0.06, 0.07)},
        {"pitch": -2.0, "yaw": 0.0, "lux": 2.0, "temperature": 8000.0, "source_angle": 1.0, "volumetric": 1.0},
        {"skylight": 0.8, "mie_scale": 0.015, "mie_anisotropy": 0.75},
        {"density": 0.02, "falloff": 0.15, "start_m": 100, "volumetric": True, "scattering": 0.6,
         "extinction": 0.6, "albedo": (150, 165, 200), "z_m": 0.0},
        {"bottom_km": 1.8, "height_km": 2.5},
        {"exposure_bias": 1.0, "bloom": 1.1, "saturation": 1.1, "contrast": 1.08, "white_temp": 6200,
         "vignette": 0.4, "tint": (0.97, 0.98, 1.05), "motion_blur": 0.15},
        dict(_GLOW_BASE, pool=((0.2, 0.8, 1.0), 12.0), capsule=((0.8, 0.9, 1.0), 25.0),
             tree_glow=((0.9, 0.2, 0.9), 25.0)),
        kit_scale={"road": (0.42, 0.42, 0.45)},   # darker asphalt so the full street grid reads against the ground
        rough={"road": 0.45, "deck": 0.6}),       # wet asphalt, like NewYork
    # night: neon, lamps and aviation lights; Fuji on the horizon to the WSW
    "Tokyo": _osm_city(
        "tokyo.json", _osm_terrain(a_tint=(0.7, 0.7, 0.74)), {"color": (0.02, 0.04, 0.06)},
        {"pitch": -1.5, "yaw": 160.0, "lux": 1.5, "temperature": 9000.0, "source_angle": 1.0, "volumetric": 1.0},
        {"skylight": 0.7, "mie_scale": 0.010, "mie_anisotropy": 0.7},
        {"density": 0.016, "falloff": 0.18, "start_m": 80, "volumetric": True, "scattering": 0.6,
         "extinction": 0.8, "albedo": (120, 130, 165), "z_m": 0.0},
        {"bottom_km": 1.6, "height_km": 3.0},
        {"exposure_bias": 0.8, "bloom": 1.2, "saturation": 1.1, "contrast": 1.1, "white_temp": 5800,
         "vignette": 0.5, "tint": (0.96, 0.98, 1.04), "motion_blur": 0.15},
        dict(_GLOW_BASE, neon_pink=((1.0, 0.1, 0.55), 35.0), neon_cyan=((0.1, 0.9, 1.0), 35.0),
             neon_yellow=((1.0, 0.85, 0.1), 30.0), neon_green=((0.2, 1.0, 0.3), 30.0),
             neon_red=((1.0, 0.1, 0.05), 35.0), neon_blue=((0.15, 0.3, 1.0), 35.0)),
        kit_scale={"road": (0.42, 0.42, 0.45)},   # darker asphalt so the full street grid reads against the ground
        rough={"road": 0.45, "deck": 0.6},        # wet asphalt, like NewYork
        backdrop={"texture": "snow_02", "tile": 9000.0, "tint": (0.8, 0.84, 0.95)}),
    # moody Pacific Northwest overcast with a low sun breaking through from the SW (late-afternoon sun breaks over
    # the Olympics), wet streets (low roughness on asphalt / decks / piers), Rainier and the Olympics on the horizon
    "Seattle": _osm_city(
        "seattle.json", _osm_terrain(a_tint=(0.70, 0.71, 0.73), b_tint=(0.42, 0.62, 0.36)),
        {"color": (0.025, 0.05, 0.06)},
        {"pitch": -16.0, "yaw": 235.0, "lux": 6.0, "temperature": 5600.0, "source_angle": 4.0, "volumetric": 1.2},
        {"skylight": 1.2, "mie_scale": 0.03, "mie_anisotropy": 0.75},
        {"density": 0.03, "falloff": 0.1, "start_m": 120, "volumetric": True, "scattering": 0.8,
         "extinction": 0.7, "albedo": (196, 202, 210), "z_m": 0.0},
        {"bottom_km": 0.9, "height_km": 2.4},
        {"exposure_bias": 0.4, "bloom": 0.7, "saturation": 0.9, "contrast": 1.05, "white_temp": 6500,
         "vignette": 0.38, "tint": (0.96, 0.99, 1.03), "motion_blur": 0.15},
        dict(_GLOW_BASE, ferry_light=((1.0, 0.9, 0.7), 10.0), neon_red=((1.0, 0.1, 0.05), 35.0),
             clock=((1.0, 0.95, 0.85), 12.0)),
        backdrop={"texture": "snow_02", "tile": 9000.0, "tint": (0.86, 0.9, 0.98)},
        rough={"road": 0.35, "deck": 0.5, "pier": 0.45, "rail": 0.6, "fac_glass": 0.6, "fac_black": 0.5,
               "roof_grey": 0.6, "roof_dark": 0.6}),
    # Cornell: clear late-summer afternoon, warm sun from the south-west over Libe Slope, light haze in the gorges
    "Cornell": _osm_city(
        "cornell.json", _osm_terrain(a_tint=(0.76, 0.75, 0.73), b_tint=(0.36, 0.60, 0.28)), {"color": (0.03, 0.07, 0.07)},
        {"pitch": -34.0, "yaw": 40.0, "lux": 9.0, "temperature": 5200.0, "source_angle": 0.6, "volumetric": 1.2},
        {"skylight": 1.1, "mie_scale": 0.02, "mie_anisotropy": 0.75},
        {"density": 0.014, "falloff": 0.12, "start_m": 150, "volumetric": True, "scattering": 0.7,
         "extinction": 0.6, "albedo": (210, 215, 225), "z_m": 0.0},
        {"bottom_km": 1.6, "height_km": 2.4},
        {"exposure_bias": 0.3, "bloom": 0.6, "saturation": 1.06, "contrast": 1.04, "white_temp": 6400,
         "vignette": 0.32, "tint": (1.0, 1.0, 1.0), "motion_blur": 0.15},
        dict(_GLOW_BASE, clock=((1.0, 0.95, 0.85), 12.0), neon_cyan=((0.15, 0.65, 1.0), 16.0)),
        rough={"fac_glass": 0.5, "fac_glass2": 0.5}),
})


# Build order. In game the number keys follow AFpvDronePawn::MapCycle:
# 1 Alpine, 2 Canyon, 3 Bando, 4 FreeFly, 5 Coast, 6 Autumn, 7 Snow, 8 City, 9 LosAngeles, 0 NewYork,
# then Seattle, Jakarta, Singapore, Tokyo with M / N / D-pad.
ORDER = ["Alpine", "Canyon", "Bando", "Coast", "Autumn", "Snow", "City", "LosAngeles",
         "NewYork", "Seattle", "Jakarta", "Singapore", "Tokyo", "Cornell"]

GATE_COLORS = [(0.0, 0.85, 1.0), (1.0, 0.1, 0.8), (1.0, 0.45, 0.0), (0.2, 1.0, 0.2)]
