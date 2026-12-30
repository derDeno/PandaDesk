"""Use the same ESP Component Registry package as the firmware."""
from pathlib import Path

core = Path(__file__).resolve().parents[1] / "managed_components/derdeno__pandacore"
