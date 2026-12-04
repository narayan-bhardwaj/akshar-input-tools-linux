"""
Akshar Input Tools Linux - CLI & Application Entry Point.
"""
import sys
from pathlib import Path

# Ensure package root is in sys.path
REPO_ROOT = Path(__file__).resolve().parent.parent
if str(REPO_ROOT) not in sys.path:
    sys.path.insert(0, str(REPO_ROOT))

from src.app import main

if __name__ == "__main__":
    sys.exit(main())
