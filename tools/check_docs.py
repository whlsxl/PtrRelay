"""Check local Markdown links and the requirement/plan ID mapping."""
import re
from pathlib import Path

root = Path(__file__).resolve().parents[1]
for folder in (root, root / "docs", root / "dev-docs"):
    files = folder.glob("*.md") if folder == root else folder.rglob("*.md")
    for path in files:
        for link in re.findall(r"\]\(([^)]+)\)", path.read_text(encoding="utf-8")):
            if link.startswith(("https://", "http://", "#")):
                continue
            target = (path.parent / link.split("#")[0]).resolve()
            if root not in target.parents or not target.is_file():
                raise SystemExit(f"Invalid link in {path.name}: {link}")

seen = set()
for topic in ("desktop", "interop"):
    for folder in ("requirements", "plans"):
        base = root / "dev-docs" / folder
        if f"({topic}.md)" not in (base / "index.md").read_text(encoding="utf-8"):
            raise SystemExit(f"Index missing {topic}")
        body = (base / (topic + ".md")).read_text(encoding="utf-8")
        ids = re.findall(r"^\| (F\d+)\b", body, re.M)
        if not ids or len(ids) != len(set(ids)):
            raise SystemExit(f"Missing or duplicate IDs in {folder}/{topic}")
        if folder == "requirements":
            expected = set(ids)
            if seen & expected:
                raise SystemExit("Duplicate requirement IDs across topics")
            seen.update(expected)
        elif set(ids) != expected:
            raise SystemExit(f"Mismatched plan IDs for {topic}")
print(f"Checked local links and {len(seen)} paired requirements")
