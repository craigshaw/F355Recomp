"""Link and run the whole generated CPU with no Flycast build, headers or objects."""
import argparse
import subprocess
import tempfile
from pathlib import Path

import region_check as reference
from region_check import BASE, CPU, GEN, HERE, ROOT, digest, read, require
from unit_build import BUILD, DREAM, GENERATED, build_objects, includes
import native_graph


def check(plan, jobs):
    require(not plan["host"] and "base_fp" in plan, "Incomplete CPU generation")
    objects = build_objects(plan, isolated=True, jobs=jobs)
    with tempfile.TemporaryDirectory(dir=BUILD) as directory:
        tmp = Path(directory)
        for source in [HERE / "machine.cpp", CPU / "fast_angles.cpp", DREAM / "src/sh4/fsca.cpp"]:
            report = tmp / (source.stem + ".deps.json")
            subprocess.run(["cl.exe", "/nologo", "/c", "/O2", "/MD", "/std:c++20", "/EHsc",
                            "/fp:strict", "/fp:except-", f"/I{CPU}", f"/I{DREAM / 'include'}",
                            "/sourceDependencies", report, source], cwd=tmp, check=True)
            for path in includes(report):
                require("flycast" not in str(path).lower() and
                        (not path.is_relative_to(ROOT) or path.is_relative_to(CPU)
                         or path.is_relative_to(DREAM) or path == HERE / "cases.h"),
                        f"Unexpected dependency {path}")
            objects.append(tmp / (source.stem + ".obj"))
        # No retained linker settings, library paths or release objects.
        (tmp / "core.rsp").write_text("".join(f'"{o}"\n' for o in objects))
        subprocess.run(["link.exe", "/NOLOGO", "/OUT:core.exe", "@core.rsp"], cwd=tmp, check=True)
        expected = read(BASE / "region-check/reference.json")
        images = reference.checkpoints(tmp)
        inputs = {p.name: digest(p) for p in [*images, *tmp.glob("*.bin"), HERE / "cases.h"]}
        require(inputs == expected["inputs"], "Changed fixtures, rerun region_check.py")
        reference.compare(expected["results"], reference.execute(tmp, "core.exe", images))
        subprocess.run([tmp / "core.exe", "--resume"], cwd=tmp, check=True, timeout=30)
        require(digest(tmp / "continued.bin") == digest(tmp / "resumed.bin"), "Restart diverged")
        print(f'{len(plan["cpu"])} generated sources linked, CPU and RAM matched across restart')


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--jobs", type=int, default=6, choices=range(1, 33))
    args = parser.parse_args()
    reference.build_env()
    check(native_graph.generate(GEN, GENERATED), args.jobs)


if __name__ == "__main__":
    main()
