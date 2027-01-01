"""Exercise real client/server processes, including unavailable-server behavior."""

from pathlib import Path
import selectors
import subprocess
import sys
import tempfile


def main():
    server_path, client_path = sys.argv[1:]
    server = subprocess.Popen(
        [server_path, '--port', '0'],
        stdout=subprocess.PIPE,
        text=True,
    )
    try:
        # Wait for an explicit readiness message instead of guessing a sleep time.
        with selectors.DefaultSelector() as selector:
            selector.register(server.stdout, selectors.EVENT_READ)
            if not selector.select(timeout=5):
                raise RuntimeError('Coordinator did not report readiness')
        line = server.stdout.readline().strip()
        prefix = 'Coordinator listening on 127.0.0.1:'
        if not line.startswith(prefix):
            raise RuntimeError(f'Unexpected coordinator output: {line}')
        port = line.removeprefix(prefix)
        for _ in range(2):
            result = subprocess.run(
                [client_path, 'ping', '--port', port],
                capture_output=True, text=True, timeout=5,
            )
            if result.returncode != 0 or 'replied: pong' not in result.stdout:
                raise RuntimeError(f'Ping failed: {result.stdout} {result.stderr}')
        # Each invocation is a new process. The server must retain both jobs.
        def call(*args, expected=0):
            reply = subprocess.run(
                [client_path, *args, '--port', port],
                capture_output=True, text=True, timeout=5,
            )
            if reply.returncode != expected:
                raise RuntimeError(f'{args}: {reply.stdout} {reply.stderr}')
            return reply.stdout if expected == 0 else reply.stderr

        first = call('submit', '--resolution', '720p', '--chunk-duration', '6')
        second = call('submit')
        if 'Resolution: 720p' not in first or 'Chunk duration: 6 seconds' not in first:
            raise RuntimeError(first)
        if 'Resolution: 360p' not in second or 'Chunk duration: 10 seconds' not in second:
            raise RuntimeError(second)
        for submission in (first, second):
            job_id = submission.splitlines()[0].removeprefix('Job ID: ')
            if 'State: PENDING' not in submission or call('status', job_id) != submission:
                raise RuntimeError(f'Incorrect job snapshot: {submission}')
        with tempfile.TemporaryDirectory() as directory:
            path = Path(directory) / 'binary input.mp4'
            path.write_bytes(bytes(range(256)) * 512 + b'end')
            ready = call('upload', job_id, str(path))
            if 'State: READY' not in ready or 'Input bytes: 131075' not in ready:
                raise RuntimeError(ready)
            if call('status', job_id) != ready:
                raise RuntimeError('Upload state was not retained')
            if 'gRPC status 9' not in call('upload', job_id, str(path), expected=1):
                raise RuntimeError('Expected duplicate upload rejection')

        if 'gRPC status 5' not in call('status', 'missing', expected=1):
            raise RuntimeError('Expected NOT_FOUND')
        if 'gRPC status 3' not in call('submit', '--codec', 'av1', expected=1):
            raise RuntimeError('Expected INVALID_ARGUMENT')

        for arguments in (
            ['--port', '0'], ['--port', '65536'], ['--port', 'abc'],
            ['--port'], ['--unknown', '1'],
        ):
            result = subprocess.run(
                [client_path, 'ping', *arguments],
                capture_output=True, text=True, timeout=5,
            )
            if result.returncode != 1:
                raise RuntimeError(f'Invalid arguments accepted: {arguments}')
    finally:
        server.terminate()
        try:
            server.wait(timeout=5)
        except subprocess.TimeoutExpired:
            server.kill()
            server.wait()
        server.stdout.close()

    result = subprocess.run(
        [client_path, 'ping', '--port', port],
        capture_output=True, text=True, timeout=5,
    )
    if result.returncode != 1 or 'Ping failed' not in result.stderr:
        raise RuntimeError('Unavailable coordinator was not reported as a failure')
    print('Passed: separate-process Ping, job submission and lookup, argument validation, unavailable server.')


if __name__ == '__main__':
    main()
