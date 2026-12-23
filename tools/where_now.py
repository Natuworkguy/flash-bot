"""Where everybody is, for the Flash Bot page: what locate.py last wrote, printed. The page asks for it by pressing a
hidden button of this extension's, which only an owner or admin of this Flash can, and which answers that page alone."""

from __future__ import annotations

import json
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))

import robot as bot

if __name__ == "__main__":
    print(json.dumps(bot.where_now()))
