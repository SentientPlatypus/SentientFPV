"""Per-city configs for realcity.py. One module per city; each exports CONFIG (dict) and optionally
terrain_edits(c, h_real), landmarks(c) and gates(c) hooks. Register new cities in CITIES below."""
from . import losangeles

CITIES = {
    "LosAngeles": losangeles,
}
