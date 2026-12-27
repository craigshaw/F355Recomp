"""Copy input settings and mappings from a closed Flycast run into a new runtime.

CPU, graphics, logging and recording-mode settings remain those of the new run.
"""
import argparse
import configparser
import hashlib
import json
from pathlib import Path
import shutil


def read_config(path):
    config = configparser.ConfigParser(interpolation=None, delimiters=('=',), strict=False)
    config.optionxform = str
    with path.open(encoding='utf-8-sig') as stream:
        config.read_file(stream)
    return config


def copy_settings(source, destination):
    if source.resolve() == destination.resolve():
        raise ValueError('Source and destination must differ')
    original = read_config(source / 'emu.cfg')
    target = read_config(destination / 'emu.cfg')
    settings = {}
    for section in original.sections():
        for key, value in original.items(section):
            if section != 'input' and not key.startswith('input.'):
                continue
            if not target.has_section(section):
                target.add_section(section)
            target.set(section, key, value)
            settings.setdefault(section, {})[key] = value
    mapping_files = sorted((source / 'mappings').glob('*.cfg'))
    hashes = []
    if mapping_files:
        (destination / 'mappings').mkdir(exist_ok=True)
        for mapping in mapping_files:
            copied = destination / 'mappings' / mapping.name
            if copied.exists():
                raise FileExistsError(copied)
            shutil.copyfile(mapping, copied)
            hashes.append({'name': mapping.name, 'sha256': hashlib.sha256(copied.read_bytes()).hexdigest()})
    with (destination / 'emu.cfg').open('w', encoding='utf-8', newline='\n') as stream:
        target.write(stream)
    manifest = {'source': str(source.resolve()), 'input_settings': settings, 'mapping_files': hashes}
    (destination / 'controller-seed.json').write_text(json.dumps(manifest, indent=2) + '\n', encoding='utf-8')
    print(f'Copied controller settings and {len(mapping_files)} mapping file(s).')


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('source_runtime', type=Path)
    parser.add_argument('destination_runtime', type=Path)
    args = parser.parse_args()
    copy_settings(args.source_runtime, args.destination_runtime)
