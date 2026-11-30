"""Explicit real DDS-XRCE agent test; owns its test sockets and child processes."""
import argparse
import json
import os
from pathlib import Path
import re
import socket
import subprocess
import time


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('executable', type=Path)
    parser.add_argument('--agent', type=Path, required=True)
    parser.add_argument('--output-dir', type=Path, required=True)
    parser.add_argument('--library-path')
    args = parser.parse_args()
    args.output_dir.mkdir(parents=True, exist_ok=True)
    with socket.socket(socket.AF_INET, socket.SOCK_DGRAM) as probe:
        probe.bind(('127.0.0.1', 0))
        port = probe.getsockname()[1]
    env = os.environ.copy()
    if args.library_path:
        env['LD_LIBRARY_PATH'] = args.library_path
    env['DDS_PARTICIPANT_PROFILE'] = 'espos_test_loopback'
    profile = Path(__file__).resolve().parent / 'agent_loopback.xml'
    flags = subprocess.CREATE_NO_WINDOW if os.name == 'nt' else 0
    results = []
    with (args.output_dir / 'agent.log').open('wb') as log:
        agent = subprocess.Popen([str(args.agent.resolve()), 'udp4', '-p', str(port), '-r', str(profile)],
                                 cwd=args.output_dir, env=env, stdin=subprocess.DEVNULL,
                                 stdout=log, stderr=subprocess.STDOUT, creationflags=flags)
        try:
            time.sleep(0.25)
            if agent.poll() is not None:
                raise RuntimeError('Test agent exited: ' + (args.output_dir/'agent.log').read_text(errors='replace'))
            domain = 150 + (os.getpid() % 50)
            for index, (mode, payload, mtu) in enumerate([
                ('reliable', 'real DDS reliable roundtrip', 512),
                ('best-effort', 'real DDS best-effort roundtrip', 512),
                ('reliable', 'fragmented-' + '0123456789' * 88, 256),
            ]):
                command = [str(args.executable.resolve()), '127.0.0.1', str(port), str(0x45535000+index+1),
                           mode, payload, str(domain), str(mtu)]
                completed = subprocess.run(command, env=env, text=True, stdout=subprocess.PIPE,
                                           stderr=subprocess.STDOUT, timeout=45, creationflags=flags)
                (args.output_dir / f'roundtrip-{index}.log').write_text(completed.stdout)
                assert completed.returncode == 0 and 'DDS_EXAMPLE_OK' in completed.stdout, completed.stdout
                results.append({'mode': mode, 'payload_bytes': len(payload), 'mtu': mtu, 'passed': True})
                print('DDS_AGENT_ROUNDTRIP', mode, len(payload), 'MTU', mtu, flush=True)
            # Agent-side profile rejection must be distinguished from timeout/I/O.
            negative_env = dict(env, DDS_PARTICIPANT_PROFILE='espos_profile_that_does_not_exist')
            completed = subprocess.run([str(args.executable.resolve()), '127.0.0.1', str(port),
                                       str(0x45535010), 'reliable', 'negative', str(domain)],
                                      env=negative_env, text=True, stdout=subprocess.PIPE,
                                      stderr=subprocess.STDOUT, timeout=15, creationflags=flags)
            (args.output_dir/'agent-rejection.log').write_text(completed.stdout)
            match = re.search(r'agent=0x([0-9a-fA-F]{2})', completed.stdout)
            assert completed.returncode != 0 and match and int(match.group(1), 16) not in (0, 1, 255), completed.stdout
            results.append({'agent_rejection': True, 'passed': True})
        finally:
            if agent.poll() is None:
                agent.terminate()
            try:
                agent.wait(timeout=8)
            except subprocess.TimeoutExpired:
                agent.kill()
                agent.wait(timeout=5)
            (args.output_dir/'results.json').write_text(json.dumps({
                'checks': results, 'agent_port': port, 'owned_agent_stopped': agent.poll() is not None,
                'participant_transport': 'UDPv4 loopback only', 'domain': locals().get('domain')}, indent=2)+'\n')
    print('DDS_AGENT_INTEROP_OK checks=' + str(len(results)) + ' owned_agent_stopped=True')


if __name__ == '__main__':
    main()
