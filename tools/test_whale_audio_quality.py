"""Play a fixed PCM source on a physical S3 and collect bounded audio diagnostics.

No model calls; COM serial control lines stay low to avoid resetting the board.
"""
import argparse
import base64
import hashlib
import json
import pathlib
import select
import socket
import struct
import threading
import time
import wave
import zlib
from urllib.parse import parse_qsl, quote


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument('--wav', required=True)
    parser.add_argument('--output', required=True)
    parser.add_argument('--port', type=int, default=9000)
    parser.add_argument('--serial', default='COM3')
    parser.add_argument('--pause-ms', type=int, default=0)
    parser.add_argument('--require-no-gaps', action='store_true')
    parser.add_argument('--expect-rebuffer', action='store_true')
    parser.add_argument('--nodelay', action='store_true')
    args = parser.parse_args()
    if not 0 <= args.pause_ms <= 9000:
        parser.error('--pause-ms must be between 0 and 9000')
    if args.expect_rebuffer and (not args.pause_ms or args.require_no_gaps):
        parser.error('--expect-rebuffer requires a pause and cannot require no gaps')
    with wave.open(args.wav, 'rb') as source:
        assert (source.getframerate(), source.getnchannels(), source.getsampwidth()) == (16000, 1, 2)
        pcm = source.readframes(source.getnframes())
    assert 0 < len(pcm) <= 1280000
    report = {'result': 'RUNNING', 'pcm_bytes': len(pcm), 'pcm_crc32': zlib.crc32(pcm),
              'source_sha256': hashlib.sha256(pcm).hexdigest(), 'pause_ms': args.pause_ms, 'nodelay': args.nodelay, 'audio_logs': []}
    stopped = threading.Event()
    serial_port = None
    try:
        import serial
        serial_port = serial.Serial(port=None, baudrate=115200, timeout=.1)
        serial_port.dtr = serial_port.rts = False
        serial_port.port = args.serial
        serial_port.open()
        def capture():
            pending = bytearray()
            while not stopped.is_set():
                pending.extend(serial_port.read(2048))
                while b'\n' in pending:
                    line, _, pending = pending.partition(b'\n')
                    if b'whale_audio' in line:
                        report['audio_logs'].append(line.decode('utf-8', 'replace').strip())
                if len(pending) > 8192:
                    pending.clear()
        reader = threading.Thread(target=capture, daemon=True)
        reader.start()
    except (ImportError, OSError):
        report['serial_capture'] = False
    listener = socket.socket()
    listener.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
    listener.bind(('0.0.0.0', args.port))
    listener.listen(1)
    listener.settimeout(50)
    board = None
    try:
        board, _ = listener.accept()
        if args.nodelay:
            board.setsockopt(socket.IPPROTO_TCP, socket.TCP_NODELAY, 1)
        board.settimeout(5)
        incoming, buffer, sequence = [], bytearray(), 0
        def receive(timeout=.05):
            if select.select([board], [], [], timeout)[0]:
                data = board.recv(65536)
                if not data:
                    raise EOFError('board disconnected')
                buffer.extend(data)
            while len(buffer) >= 4:
                length = struct.unpack('>I', buffer[:4])[0]
                assert 0 < length <= 8192
                if len(buffer) < length + 4:
                    break
                fields = bytes(buffer[4:length + 4]).decode().split('|', 10)
                del buffer[:length + 4]
                assert len(fields) == 11
                if fields[6:8] == ['robomind-s3', 'console']:
                    incoming.append((fields[8], dict(parse_qsl(fields[10].replace(';', '&'), keep_blank_values=True))))
        def wait(topic, check, timeout=12):
            end = time.monotonic() + timeout
            while time.monotonic() < end:
                receive()
                for i, (kind, values) in enumerate(incoming):
                    if kind == topic and check(values):
                        return incoming.pop(i)[1]
            raise AssertionError('No board confirmation: ' + topic)
        def send(topic, payload):
            nonlocal sequence
            sequence += 1
            packet = f'1|event|at_least_once|{sequence}|{round(time.time()*1000)}|30000|console|robomind-s3|{topic}|audio-test|{payload}'.encode()
            assert len(packet) <= 2048
            board.sendall(struct.pack('>I', len(packet)) + packet)
        wait('ui/capabilities', lambda v: v.get('pcm') == '16000', 20)
        for action in ['immersion', 'volume_20']:
            identifier = 'nav-' + action
            send('ui/navigation', f'id={identifier};action={action}')
            wait('ui/view_state', lambda v: v.get('control') == identifier)
        identifier = 'audio-quality-' + str(round(time.time()))
        send('ui/assistant_state', f'id={identifier};state=thinking;text=')
        wait('ui/audio_status', lambda v: v.get('id') == identifier and v.get('received') == '0')
        send('ui/audio_start', f'id={identifier};seq=0;bytes={len(pcm)};text=' + quote('对比播放同一段少女声音，请留意杂音和断续。'))
        latest = wait('ui/audio_status', lambda v: v.get('id') == identifier and v.get('rendered') == '1')
        sent, block, paused = 0, 0, False
        report['samples'] = []
        deadline = time.monotonic() + len(pcm)/32000 + 30
        while time.monotonic() < deadline:
            receive(.005)
            for kind, values in incoming:
                if kind == 'ui/audio_status' and values.get('id') == identifier:
                    latest = values
                    report['samples'].append({k: values[k] for k in ('received', 'played', 'free', 'underruns', 'dma_gaps') if k in values})
            incoming.clear()
            if latest.get('error'):
                raise AssertionError(latest['error'])
            if latest.get('done') == '1':
                break
            if args.pause_ms and sent >= len(pcm)//2 and not paused:
                paused = True
                time.sleep(args.pause_ms/1000)
            free = int(latest['free']) - (sent - int(latest['received']))
            for _ in range(8):
                count = min(768, len(pcm)-sent)
                if not count or free < count:
                    break
                send('ui/audio_chunk', f'id={identifier};segment=0;seq={block};data=' + base64.b64encode(pcm[sent:sent+count]).decode())
                sent += count
                free -= count
                block += 1
        assert latest.get('done') == '1' and int(latest['played']) == int(latest['received']) == len(pcm), latest
        if 'crc32' in latest:
            assert int(latest['crc32']) == zlib.crc32(pcm), latest
        if args.require_no_gaps:
            assert int(latest['underruns']) == int(latest['dma_gaps']) == 0, latest
        if args.expect_rebuffer:
            assert int(latest['underruns']) == 1 and int(latest['dma_gaps']) > 0, latest
        report['final'] = latest
        time.sleep(.25)
        report['result'] = 'PASS'
        print('PASS fixed audio:', json.dumps(latest), flush=True)
    except Exception as error:
        report.update(result='FAIL', error=str(error))
        raise
    finally:
        stopped.set()
        if serial_port and serial_port.is_open:
            reader.join(timeout=1)
            serial_port.close()
        destination = pathlib.Path(args.output)
        destination.parent.mkdir(parents=True, exist_ok=True)
        destination.write_text(json.dumps(report, ensure_ascii=False, indent=2), encoding='utf-8')
        if board:
            board.close()
        listener.close()


if __name__ == '__main__':
    main()
