"""Deterministic translation-unit partitioning and guarded incremental publishing."""
import hashlib
import json
import re
from pathlib import Path


def digest(data):
    return hashlib.sha256(data).hexdigest()


def split_source(source, anchors, shards=64):
    """Only change function linkage and placement; preserve every function body."""
    if not 1 <= shards <= 256:
        raise ValueError('Expected 1..256 shards')
    table_at = source.index('const Entry entries[]={')
    prefix_end = source.index('namespace f355aot {') + len('namespace f355aot {\n')
    prefix, table = source[:prefix_end], source[table_at:]
    sections = re.split(r'(?=^(?:static (?:Result|Control|void) |Result fp_))',
                        source[prefix_end:table_at], flags=re.M)
    helpers, units = {}, {}
    for section in filter(None, sections):
        match = re.match(r'(?:static )?(?:Result|Control|void) (\w+)\(', section)
        if not match:
            raise ValueError('Unrecognized generated function')
        name = match[1]
        (units if name.startswith('block_') else helpers)[name] = section
    if len(units) != len(anchors):
        raise ValueError('Unit anchor count differs')
    buckets = [[] for _ in range(shards)]
    for number, anchor in enumerate(anchors):
        bucket = (((anchor >> 1) * 2654435761) & 0xffffffff) * shards >> 32
        buckets[bucket].append(units[f'block_{number}'])
    declarations = ''.join(f'void {name}(BlockExecution& b);\n' for name in units)
    files = {'live.cpp': prefix + ''.join(helpers.values()) + declarations + table}
    for number, bodies in enumerate(buckets):
        body = ''.join(bodies)
        used = set(re.findall(r'b\.(?:step|branch)<(\w+)', body))
        definitions = ''.join(value for name, value in helpers.items() if name in used)
        if used - helpers.keys():
            raise ValueError('Missing unit helper')
        files[f'live-unit-{number:03}.cpp'] = prefix + definitions + body.replace(
            'static void block_', 'void block_') + '}\n'
    return files


def verify_equivalence(original, files):
    """Independently check all helper/unit bodies and the dispatch table."""
    # Extract with boundary markers instead of parsing C++ expressions/braces.
    def extract(source):
        pieces = re.split(r'(?=^(?:(?:static )?(?:Result|Control|void) \w+\(|const Entry entries\[\]))', source, flags=re.M)
        result = {}
        for piece in pieces:
            match = re.match(r'(?:static )?(?:Result|Control|void) (\w+)\([^\n]*', piece)
            if not match or '{' not in match[0]:
                continue
            # Every generated body ends either on its signature line or at an
            # unindented closing brace. Ignore the surrounding namespace close.
            end = piece.index('\n') + 1 if match[0].endswith('}') else piece.index('\n}\n') + 3
            body = piece[:end].removeprefix('static ')
            if match[1] in result and result[match[1]] != body:
                raise ValueError('Conflicting helper bodies')
            result[match[1]] = body
        return result
    expected, actual, unit_names = extract(original), {}, set()
    for source in files.values():
        for name, body in extract(source).items():
            if name.startswith('block_'):
                if name in unit_names:
                    raise ValueError('Duplicate unit definition')
                unit_names.add(name)
            if name in actual and actual[name] != body:
                raise ValueError('Conflicting shard helper')
            actual[name] = body
    if actual != expected:
        raise ValueError('Generated function bodies differ')
    if files['live.cpp'].split('const Entry entries[]={', 1)[1] != original.split('const Entry entries[]={', 1)[1]:
        raise ValueError('Dispatch table differs')
    return dict(functions=len(expected), units=len(unit_names), passed=True)


def managed_files(output):
    manifest = output / 'live.json'
    if not manifest.exists():
        raise ValueError('Incremental output has no live.json manifest')
    report = json.loads(manifest.read_text())
    records = report.get('generated_files')
    if not records:
        raise ValueError('Output predates incremental generation; use a new directory')
    for name, expected in records.items():
        if Path(name).name != name:
            raise ValueError('Unsafe generated filename')
        path = output / name
        if not path.is_file() or digest(path.read_bytes()) != expected:
            raise ValueError(f'Generated file changed outside generator: {path}')
    return records


def publish(staging, output, update=False):
    """Validate ownership before writes and leave identical bytes/mtimes alone."""
    previous = managed_files(output) if output.exists() and update else {}
    if output.exists() and not update:
        raise FileExistsError(output)
    files = {path.name: path.read_bytes() for path in staging.iterdir() if path.is_file()}
    for name in files:
        target = output / name
        if target.exists() and name not in previous and name != 'live.json':
            raise ValueError(f'Refusing to overwrite unmanaged file: {target}')
    output.mkdir(parents=True, exist_ok=True)
    changed = []
    # Manifest last; interrupted publication fails integrity checks on reuse.
    for name in sorted(files, key=lambda name: (name == 'live.json', name)):
        target = output / name
        if not target.exists() or target.read_bytes() != files[name]:
            target.write_bytes(files[name])
            changed.append(name)
    # Retired files remain on disk but are not listed or compiled.
    return changed
