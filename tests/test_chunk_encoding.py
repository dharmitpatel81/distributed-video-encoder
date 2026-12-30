"""Integration checks using generated media; run after building video-client."""

import json
import os
import shutil
from pathlib import Path
import subprocess
import tempfile
import unittest


CLIENT = Path(__file__).resolve().parents[1] / 'build' / 'video-client'


class ChunkEncodingTests(unittest.TestCase):
    def test_chunk_workflow(self):
        with tempfile.TemporaryDirectory(prefix='encoding test ') as directory:
            root = Path(directory)
            source = root / 'source.mp4'
            subprocess.run([
                'ffmpeg', '-v', 'error', '-f', 'lavfi', '-i',
                'testsrc2=size=320x180:rate=30', '-f', 'lavfi', '-i',
                'sine=frequency=440:sample_rate=48000', '-t', '6',
                '-c:v', 'libx264', '-g', '30', '-sc_threshold', '0',
                '-c:a', 'aac', str(source),
            ], check=True)

            def encode(input_path, name, extra, success=True):
                output = root / name
                result = subprocess.run([
                    str(CLIENT), 'encode', str(input_path), '--output',
                    str(output), *extra,
                ], capture_output=True, text=True)
                self.assertEqual(result.returncode, 0 if success else 1,
                                 result.stderr)
                self.assertFalse(list(root.glob('.video-client-*')))
                return output, result

            output, result = encode(source, 'chunked.mp4',
                                    ['--chunk-duration', '2'])
            self.assertIn('Encoding chunk 3 of 3', result.stdout)
            probe = subprocess.run([
                'ffprobe', '-v', 'error', '-count_frames', '-show_streams',
                '-of', 'json', str(output),
            ], capture_output=True, text=True, check=True)
            video, audio = json.loads(probe.stdout)['streams']
            self.assertEqual(video['nb_read_frames'], '180')
            self.assertEqual((video['width'], video['height']), (640, 360))
            self.assertLess(abs(float(video['duration']) - 6), 0.04)
            self.assertLess(abs(float(audio['duration']) - 6), 0.04)
            subprocess.run(['ffmpeg', '-v', 'error', '-xerror', '-i',
                            str(output), '-f', 'null', '-'], check=True)

            # Audio must be copied from the original, including packet order.
            audio_hashes = []
            for path in (source, output):
                probe = subprocess.run([
                    'ffprobe', '-v', 'error', '-select_streams', 'a:0',
                    '-show_packets', '-show_data_hash', 'sha256',
                    '-show_entries', 'packet=data_hash,pts,duration',
                    '-of', 'json', str(path),
                ], capture_output=True, text=True, check=True)
                audio_hashes.append(json.loads(probe.stdout)['packets'])
            self.assertEqual(*audio_hashes)

            # Completion order must not change frame order or audio packets.
            parallel, _ = encode(source, 'parallel.mp4',
                                 ['--chunk-duration', '2', '--threads', '2'])
            probe = subprocess.run([
                'ffprobe', '-v', 'error', '-select_streams', 'a:0',
                '-show_packets', '-show_data_hash', 'sha256',
                '-show_entries', 'packet=data_hash,pts,duration',
                '-of', 'json', str(parallel),
            ], check=True, capture_output=True, text=True)
            self.assertEqual(audio_hashes[0],
                             json.loads(probe.stdout)['packets'])
            frame_hashes = []
            for path in (output, parallel):
                decoded = subprocess.run([
                    'ffmpeg', '-v', 'error', '-i', str(path), '-map', '0:v:0',
                    '-fps_mode', 'passthrough', '-f', 'framemd5', '-',
                ], check=True, capture_output=True, text=True)
                frame_hashes.append([
                    line for line in decoded.stdout.splitlines()
                    if line and not line.startswith('#')
                ])
            self.assertEqual(*frame_hashes)
            encode(source, 'more-workers.mp4',
                   ['--chunk-duration', '2', '--threads', '8'])
            for extra in (
                ['--threads', '0'], ['--threads', '-1'],
                ['--threads', '1.5'], ['--threads'],
                ['--threads', '2'],
                ['--threads', '1', '--threads', '1'],
            ):
                failed, _ = encode(source, 'bad-threads.mp4', extra, False)
                self.assertFalse(failed.exists())

            original = output.read_bytes()
            encode(source, 'chunked.mp4', ['--chunk-duration', '2'], False)
            self.assertEqual(output.read_bytes(), original)
            for value in ('0', '-1', '1.5', 'abc', '999999999999999'):
                failed, _ = encode(source, 'invalid.mp4',
                                   ['--chunk-duration', value], False)
                self.assertFalse(failed.exists())
            failed, _ = encode(source, 'duplicate.mp4',
                               ['--chunk-duration', '2', '--chunk-duration', '3'], False)
            self.assertFalse(failed.exists())
            invalid = root / 'bad.mp4'
            invalid.write_text('not video', encoding='utf-8')
            failed, _ = encode(invalid, 'failed.mp4', ['--chunk-duration', '2'], False)
            self.assertFalse(failed.exists())
            silent = root / 'silent.mp4'
            subprocess.run(['ffmpeg', '-v', 'error', '-i', str(source),
                            '-map', '0:v:0', '-c', 'copy', str(silent)], check=True)
            encode(silent, 'silent-result.mp4', ['--chunk-duration', '2'])
            encode(source, 'single-chunk.mp4', ['--chunk-duration', '60'])
            encode(source, 'whole.mp4', [])

            # Verify the public codec option in both execution paths, while
            # earlier checks continue covering commands that omit the option.
            for name, extra in (
                ('explicit-whole.mp4', []),
                ('explicit-chunks.mp4', ['--chunk-duration', '2']),
            ):
                explicit, _ = encode(source, name, ['--codec', 'h264', *extra])
                probe = subprocess.run([
                    'ffprobe', '-v', 'error', '-select_streams', 'v:0',
                    '-show_entries', 'stream=codec_name', '-of', 'json',
                    str(explicit),
                ], capture_output=True, text=True, check=True)
                self.assertEqual(
                    json.loads(probe.stdout)['streams'][0]['codec_name'],
                    'h264',
                )

            for extra, message in (
                (['--codec', 'av1'], 'Unsupported codec'),
                (['--codec'], 'Missing value for --codec'),
                (['--codec', ''], 'Missing value for --codec'),
                (['--codec', '--resolution', '720p'],
                 'Missing value for --codec'),
                (['--codec', 'h264', '--codec', 'h264'],
                 'Duplicate --codec'),
            ):
                with self.subTest(codec_arguments=extra):
                    failed, result = encode(
                        source, 'codec-error.mp4', extra, False,
                    )
                    self.assertIn(message, result.stderr)
                    self.assertFalse(failed.exists())

            # Inject failures after splitting and during merging. The wrapper writes
            # a partial output first, exercising cleanup of actual temporary files.
            real_ffmpeg = shutil.which('ffmpeg')
            wrapper = root / 'ffmpeg'
            for stage in ('encode', 'merge'):
                wrapper.write_text(
                    '#!/usr/bin/env python3\n'
                    'import os, pathlib, sys\n'
                    'args = sys.argv[1:]\n'
                    f'stage = {stage!r}\n'
                    'fail = (stage == "encode" and "libx264" in args) or '
                    '(stage == "merge" and "concat" in args)\n'
                    'if fail:\n'
                    '    pathlib.Path(args[-1]).write_text("partial")\n'
                    '    sys.exit(1)\n'
                    f'os.execv({real_ffmpeg!r}, [{real_ffmpeg!r}, *args])\n',
                    encoding='utf-8',
                )
                wrapper.chmod(0o700)
                failed = root / f'{stage}-failure.mp4'
                result = subprocess.run([
                    str(CLIENT), 'encode', str(source), '--output', str(failed),
                    '--chunk-duration', '2', '--threads', '2',
                ], capture_output=True, text=True,
                    env={**os.environ, 'PATH': str(root) + os.pathsep + os.environ['PATH']})
                self.assertEqual(result.returncode, 1)
                self.assertFalse(failed.exists())
                self.assertFalse(list(root.glob('.video-client-*')))


if __name__ == '__main__':
    unittest.main()
