"""Exercise real client/server processes, including unavailable-server behavior."""

import selectors
import subprocess
import sys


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
    print('Passed: separate-process Ping, argument validation, unavailable server.')


if __name__ == '__main__':
    main()
