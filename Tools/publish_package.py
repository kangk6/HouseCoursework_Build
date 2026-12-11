from pathlib import Path
import datetime
import hashlib
import json
import os
import shutil
import subprocess

import argparse
import re
parser = argparse.ArgumentParser(description='Publish a verified code-only update')
for name in ('version','candidate','evidence','destination'):
    parser.add_argument('--'+name, required=True)
parser.add_argument('--check-only',action='store_true')
args = parser.parse_args()
assert re.fullmatch(r'v[0-9]+\.[0-9]+\.[0-9]+-[a-z0-9-]+',args.version)
REPO = Path(__file__).resolve().parents[1]
ROOT = Path(args.destination).resolve()
CANDIDATE = Path(args.candidate).resolve()
EVIDENCE = Path(args.evidence).resolve()
VERSION = args.version
metadata = json.loads((EVIDENCE/'codex_foreground_summary.json').read_text(encoding='utf-8-sig'))
assert metadata['version'] == VERSION
COMPILED_COMMIT = metadata['compiled_source_commit']
EXPECTED = metadata['candidate_sha256']
SNAPSHOT = ROOT/'Rollback'/('before-'+VERSION+'-'+datetime.datetime.now().strftime('%Y%m%d'))



def sha(path):
    digest = hashlib.sha256()
    with Path(path).open('rb') as stream:
        for block in iter(lambda: stream.read(1048576), b''):
            digest.update(block)
    return digest.hexdigest().upper()


def read(path):
    return json.loads(Path(path).read_text(encoding='utf-8-sig'))


def atomic_json(path, value):
    pending = path.with_name(path.name + '.pending')
    pending.write_text(json.dumps(value, ensure_ascii=False, indent=2) + '\n', encoding='utf-8')
    os.replace(pending, path)


def git(*args):
    return subprocess.check_output(['git', *args], cwd=REPO, text=True, encoding='utf-8').strip()


def no_running_game():
    result = subprocess.check_output(
        ['powershell', '-NoProfile', '-Command',
         '@(Get-Process HouseCoursework -ErrorAction SilentlyContinue).Count'], text=True)
    assert result.strip() == '0', 'A house program is running'


def main():
    assert (ROOT/'release.json').is_file()
    assert CANDIDATE != (ROOT/'Windows').resolve()
    assert SNAPSHOT.resolve().is_relative_to(ROOT.resolve() / 'Rollback')
    assert args.check_only or not SNAPSHOT.exists(), 'Rollback directory already exists'
    assert args.check_only or not git('status', '--porcelain'), 'Working tree must be clean'
    commit = git('rev-parse', 'HEAD')
    assert args.check_only or git('rev-parse', VERSION + '^{}') == commit
    for directory in ('Source', 'Config'):
        assert git('rev-parse', 'HEAD:' + directory) == git('rev-parse', COMPILED_COMMIT + ':' + directory)
    no_running_game()
    summary = read(EVIDENCE / 'codex_foreground_summary.json')
    assert summary['candidate_sha256'] == EXPECTED
    assert len(summary['runs']) == 4
    for run in summary['runs']:
        assert run['benchmark_eligible'] and run['average_fps'] >= 25
        assert run['frames'] == run['foreground_frames'] and run['passed_stops'] == 47
        assert run['exit_code'] == 0 and run['log_closed']
    baseline = read(EVIDENCE / 'baseline.json')
    for case in ('overview','overview_section','storage','indoor','smart_lighting','energy','solar','household_weather','drill_restore'):
        report = read(EVIDENCE / (case + '_1080.json'))
        assert report['checks'] and all(x['passed'] for x in report['checks']), case
    comparison = read(EVIDENCE / 'publication_payload_comparison.json')
    changes = comparison['changes']
    assert {x['file'] for x in changes} == {
        r'HouseCoursework\Binaries\Win64\HouseCoursework.exe',
        r'HouseCoursework\Binaries\Win64\HouseCoursework.pdb'}
    old = read(ROOT / 'release.json')
    assert args.check_only or old['version'] == baseline['formal_version']
    for item in old['payload']:
        assert sha(ROOT / 'Windows' / item['file']) == item['sha256'].upper(), item['file']
    assert sha(CANDIDATE/'HouseCoursework/Binaries/Win64/HouseCoursework.exe') == EXPECTED
    if args.check_only:
        print('Candidate, source, functional evidence, foreground evidence and current payload verified; no files changed.')
        return
    assert all(sha(ROOT / 'Windows' / name) == value for name,value in baseline['formal_payload'].items())
    save_dir = ROOT / 'Windows/HouseCoursework/Saved'
    saves = {str(p.relative_to(save_dir)): sha(p)
             for p in save_dir.rglob('*') if p.is_file()}
    assert saves == baseline['saved'], 'Formal saves changed during acceptance'
    for item in changes:
        assert sha(CANDIDATE / item['file']) == item['candidate_sha256']
        assert sha(ROOT / 'Windows' / item['file']) == item['previous_sha256']
    # Back up only changed files and publication metadata, never the resource archive.
    SNAPSHOT.mkdir(parents=True)
    for name in ('release.json', 'VERSION.txt'):
        shutil.copy2(ROOT / name, SNAPSHOT / name)
    for item in changes:
        shutil.copy2(ROOT / 'Windows' / item['file'], SNAPSHOT / Path(item['file']).name)
    rollback = dict(previous_version=old['version'], version=VERSION,
                    previous_source_commit=old['git_commit'], source_commit=COMPILED_COMMIT,
                    publication_commit=commit, files=changes)
    atomic_json(SNAPSHOT / 'manifest.json', rollback)
    (SNAPSHOT / 'restore.ps1').write_text(r'''param([switch]$CheckOnly)
$ErrorActionPreference='Stop'
$releaseRoot=[IO.Path]::GetFullPath((Join-Path $PSScriptRoot '../..'))
if(!(Test-Path -LiteralPath (Join-Path $releaseRoot 'release.json'))){throw 'Release metadata missing'}
if(Get-Process HouseCoursework -ErrorAction SilentlyContinue){throw 'Close the house program before rollback'}
$manifest=Get-Content -LiteralPath (Join-Path $PSScriptRoot 'manifest.json') -Raw|ConvertFrom-Json
foreach($item in $manifest.files){
 $backup=Join-Path $PSScriptRoot ([IO.Path]::GetFileName($item.file))
 $destination=[IO.Path]::GetFullPath((Join-Path (Join-Path $releaseRoot 'Windows') $item.file))
 if(!$destination.StartsWith((Join-Path $releaseRoot 'Windows\'),[StringComparison]::OrdinalIgnoreCase)){throw 'Unsafe rollback path'}
 if((Get-FileHash -LiteralPath $backup).Hash -ne $item.previous_sha256){throw 'Rollback backup hash mismatch'}
 $current=(Get-FileHash -LiteralPath $destination).Hash
 if($current -ne $item.candidate_sha256 -and $current -ne $item.previous_sha256){throw 'Installed file belongs to a different version'}
 if(!$CheckOnly){Copy-Item -LiteralPath $backup -Destination $destination -Force}
}
if(!$CheckOnly){foreach($name in @('release.json','VERSION.txt')){Copy-Item -LiteralPath (Join-Path $PSScriptRoot $name) -Destination (Join-Path $releaseRoot $name) -Force}}
Write-Output $(if($CheckOnly){'Rollback files verified'}else{'Previous official version restored'})
''', encoding='utf-8-sig')
    installed = []
    try:
        no_running_game()
        for item in changes:
            target = ROOT / 'Windows' / item['file']
            pending = target.with_name(target.name + '.pending')
            assert not pending.exists()
            shutil.copy2(CANDIDATE / item['file'], pending)
            assert sha(pending) == item['candidate_sha256']
            os.replace(pending, target)
            installed.append(item)
        release = dict(old)
        release.update(version=VERSION, revision='comfort-team-update', git_commit=commit,
                       compiled_source_commit=COMPILED_COMMIT,
                       published_at=datetime.datetime.now().astimezone().isoformat(),
                       team_update=summary,
                       validation_scope=dict(current='Nine fresh 1080p offscreen functional suites, four qualified 1080p foreground routes, and scoped normal-mode keyboard/mouse UI check.',
                         evidence=str(EVIDENCE), limitations=summary['limits']),
                       patch=dict(type='Verified core executable and matching debug symbols',
                         previous_version=old['version'], content_changed=False,
                         rollback_directory=str(SNAPSHOT), team_assets='v0.23.7-gait-continuity'),
                       user_lighting_save_unchanged=True)
        for entry in release['payload']:
            for item in changes:
                if entry['file'].replace('\\', '/') == item['file'].replace('\\', '/'):
                    entry.update(sha256=item['candidate_sha256'], size=item['candidate_size'])
        for entry in release['payload']:
            assert sha(ROOT / 'Windows' / entry['file']) == entry['sha256'].upper(), entry['file']
        assert saves == {str(p.relative_to(save_dir)): sha(p) for p in save_dir.rglob('*') if p.is_file()}
        atomic_json(ROOT / 'release.json', release)
        pending_version = ROOT / 'VERSION.txt.pending'
        pending_version.write_text(VERSION + '\n', encoding='utf-8')
        os.replace(pending_version, ROOT / 'VERSION.txt')
        atomic_json(EVIDENCE / 'publication_result.json', dict(version=VERSION,
            git_commit=commit, compiled_source_commit=COMPILED_COMMIT,
            binary_sha256=sha(ROOT / 'Windows' / changes[0]['file']),
            changed_files=changes, rollback=str(SNAPSHOT), saved_files_preserved=len(saves),
            verified_payload_files=len(release['payload']), content_changed=False))
    except BaseException:
        for item in installed:
            shutil.copy2(SNAPSHOT / Path(item['file']).name, ROOT / 'Windows' / item['file'])
        for name in ('release.json', 'VERSION.txt'):
            shutil.copy2(SNAPSHOT / name, ROOT / name)
        raise
    print(json.dumps(read(EVIDENCE / 'publication_result.json'), indent=2))


if __name__ == '__main__':
    main()
