"""Export MySQL categories and run the C++ graph query with catalog IDs."""

import argparse
import csv
import io
import json
from pathlib import Path
import subprocess
import sys


def load_catalog(verify):
    from app.config import Settings
    from app.db import Database
    from app.query_builder import CATEGORY_CTE

    database = Database(Settings.from_env())
    try:
        with database.connection() as connection:
            connection.start_transaction(
                isolation_level="REPEATABLE READ", consistent_snapshot=True, readonly=True
            )
            with connection.cursor() as cursor:
                cursor.execute("SELECT id, parent_id FROM categories ORDER BY id")
                categories = cursor.fetchall()
                expected = {}
                if verify:
                    for category_id, _ in categories:
                        cursor.execute(
                            CATEGORY_CTE + "SELECT id, traversal_depth - 1 FROM category_tree",
                            (category_id,),
                        )
                        expected[category_id] = dict(cursor.fetchall())
        return categories, expected
    finally:
        database.close()


class CategorySnapshot:
    def __init__(self, categories):
        self.ids = [category_id for category_id, _ in categories]
        self.index = {category_id: index for index, category_id in enumerate(self.ids)}
        self.edges = [
            (self.index[parent_id], self.index[category_id])
            for category_id, parent_id in categories if parent_id is not None
        ]
        self.edge_lines = "".join(f"{parent} {child}\n" for parent, child in self.edges)

    def query(self, engine, category_id, workers):
        if category_id not in self.index:
            raise SystemExit(f"Unknown catalog category ID {category_id}")
        result = subprocess.run(
            [str(engine.resolve()), "query", str(workers)],
            input=f"{len(self.ids)} {len(self.edges)} {self.index[category_id]}\n{self.edge_lines}",
            capture_output=True, text=True, check=False, timeout=30,
        )
        if result.returncode:
            raise SystemExit(result.stderr.strip() or f"Graph engine exited with {result.returncode}")
        rows = {}
        for row in csv.DictReader(io.StringIO(result.stdout)):
            catalog_id = self.ids[int(row["vertex"])]
            if catalog_id in rows:
                raise SystemExit(f"Duplicate category ID in graph output: {catalog_id}")
            rows[catalog_id] = int(row["hops"])
        return rows


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    commands = parser.add_subparsers(dest="command", required=True)
    export = commands.add_parser("export")
    export.add_argument("output", type=Path)
    query = commands.add_parser("query")
    query.add_argument("snapshot", type=Path)
    query.add_argument("category_id", type=int)
    verify = commands.add_parser("verify")
    for command in (query, verify):
        command.add_argument("--engine", type=Path, required=True)
        command.add_argument("--workers", type=int, default=4)
    args = parser.parse_args()

    if args.command == "export":
        categories, _ = load_catalog(verify=False)
        args.output.write_text(json.dumps(categories, indent=2) + "\n", encoding="utf-8")
    elif args.command == "query":
        categories = json.loads(args.snapshot.read_text(encoding="utf-8"))
        rows = CategorySnapshot(categories).query(args.engine, args.category_id, args.workers)
        writer = csv.writer(sys.stdout, lineterminator="\n")
        writer.writerow(("category_id", "hops"))
        writer.writerows(rows.items())
    else:
        categories, expected = load_catalog(verify=True)
        if not categories:
            raise SystemExit("No categories found. Seed the database first.")
        snapshot = CategorySnapshot(categories)
        for category_id, sql in expected.items():
            actual = snapshot.query(args.engine, category_id, args.workers)
            if actual != sql:
                raise SystemExit(f"Category {category_id} differs: MySQL={sql}, C++={actual}")
        print(f"MySQL matched C++ for {len(expected)} source categories and "
              f"{sum(map(len, expected.values()))} reachable category-hop pairs.")


if __name__ == "__main__":
    main()
