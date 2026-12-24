"""NYC facade typologies shared by the geometry builder (facades.py) and the UE materials (ue_build.py). Pure Python."""

# window grid per typology: width and height as fractions of one bay / floor, sill height fraction,
# pier and floor-band relief (metres proud of the glass plane), residential interiors
TYPO = {
    "tenement": dict(WinW=0.46, WinH=0.56, Sill=0.24, pier=0.20, band=0.18, Resi=1),
    "prewar":   dict(WinW=0.48, WinH=0.60, Sill=0.22, pier=0.26, band=0.22, Resi=1),
    "brown":    dict(WinW=0.44, WinH=0.64, Sill=0.20, pier=0.24, band=0.22, Resi=1),
    "deco":     dict(WinW=0.52, WinH=0.64, Sill=0.18, pier=0.42, band=0.14, Resi=0),
    "civic":    dict(WinW=0.48, WinH=0.66, Sill=0.18, pier=0.32, band=0.24, Resi=0),
    "strip":    dict(WinW=0.80, WinH=0.52, Sill=0.28, pier=0.10, band=0.24, Resi=1),
    "loft":     dict(WinW=0.74, WinH=0.70, Sill=0.16, pier=0.30, band=0.20, Resi=0),
    "glass":    dict(WinW=0.96, WinH=0.84, Sill=0.04, pier=0.14, band=0.05, Resi=0, Curtain=1),
    "glassblue": dict(WinW=0.96, WinH=0.86, Sill=0.03, pier=0.12, band=0.04, Resi=0, Curtain=1),
}
# Valdrada style id -> typology
STYLE_TYPO = {0: "tenement", 1: "prewar", 2: "strip", 3: "glass", 4: "deco", 5: "brown", 6: "loft", 7: "loft",
              8: "civic", 9: "civic", 10: "strip", 11: "glassblue", 12: "tenement", 13: "strip", 14: "tenement",
              15: "strip"}
MASONRY = ["brick", "tan", "brownstone", "lime", "granite", "concrete", "painted"]

SHOPS = ["DELI & GROCERY", "PARK PHARMACY", "CORNER CAFE", "FIRST METRO BANK", "BAGELS  •  COFFEE",
         "53RD ST WINE & SPIRITS", "LEXINGTON CLEANERS", "MIDTOWN OPTICAL", "THE BARBER SHOP", "SUSHI HOUSE",
         "PIZZA  •  SLICES", "FLOWER MARKET", "HARDWARE & PAINT", "BOOKSELLERS", "TRATTORIA ROMA", "NAILS & SPA",
         "SHOE REPAIR", "PRINT • COPY • SHIP", "FITNESS CLUB", "JEWELERS", "DUMPLING KITCHEN", "GREENS & GRAINS",
         "CUSTOM TAILOR", "PET SUPPLY", "BAKERY", "STARLIGHT DINER", "GALLERY", "NEWS  •  SNACKS",
         "MARKET 24 HOURS", "URGENT CARE", "ESPRESSO BAR", "SIDEWALK SHED  •  DOB PERMIT"]
