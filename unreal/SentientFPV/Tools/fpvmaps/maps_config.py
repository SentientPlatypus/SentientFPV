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
}

# Map order = number keys in game (must match AFpvDronePawn::MapCycle).
ORDER = ["Alpine", "Canyon", "Bando"]

GATE_COLORS = [(0.0, 0.85, 1.0), (1.0, 0.1, 0.8), (1.0, 0.45, 0.0), (0.2, 1.0, 0.2)]
