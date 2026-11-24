"""Exercise the physical S3 media endpoint; no stored network credentials or model calls."""
import argparse, base64, json, pathlib, select, socket, struct, time
from urllib.parse import parse_qsl, quote


def main():
    p = argparse.ArgumentParser(); p.add_argument('--port', type=int, default=9000); p.add_argument('--output', required=True)
    args = p.parse_args(); report = {'result': 'RUNNING', 'checks': []}; incoming = []; buffer = bytearray(); seq = 0
    listener = socket.socket(); listener.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
    listener.bind(('0.0.0.0', args.port)); listener.listen(1); listener.settimeout(50)
    board, _ = listener.accept(); board.settimeout(5)
    board.setsockopt(socket.IPPROTO_TCP, socket.TCP_NODELAY, 1)

    def receive(timeout=.2):
        if select.select([board], [], [], timeout)[0]:
            data = board.recv(65536)
            if not data: raise EOFError('board disconnected')
            buffer.extend(data)
        while len(buffer) >= 4:
            n = struct.unpack('>I', buffer[:4])[0]; assert 0 < n <= 8192
            if len(buffer) < n+4: break
            raw = bytes(buffer[4:n+4]); del buffer[:n+4]
            fields = raw.decode().split('|', 10); assert len(fields) == 11, fields[:10]
            if fields[6:8] != ['robomind-s3', 'console']: continue  # PPM routes independently.
            incoming.append((fields[8], dict(parse_qsl(fields[10].replace(';', '&'), keep_blank_values=True))))

    def wait(topic, condition, timeout=10):
        until = time.monotonic()+timeout
        while time.monotonic() < until:
            receive()
            for i, (t, v) in enumerate(incoming):
                if t == topic and condition(v): return incoming.pop(i)[1]
        raise AssertionError('No endpoint confirmation: '+topic)

    def send(topic, payload, source='console'):
        nonlocal seq
        seq += 1
        raw = f'1|event|at_least_once|{seq}|{int(time.time()*1000)}|30000|{source}|robomind-s3|{topic}|probe|{payload}'.encode()
        assert len(raw) <= 2048
        board.sendall(struct.pack('>I', len(raw))+raw)

    def nav(action):
        identifier = 'nav'+str(seq+1); send('ui/navigation', f'id={identifier};action={action}')
        return wait('ui/view_state', lambda v: v.get('control') == identifier)

    def think(identifier):
        send('ui/assistant_state', f'id={identifier};state=thinking;text=')
        return wait('ui/audio_status', lambda v: v.get('id') == identifier and v.get('received') == '0')

    def start(identifier, total, segment=0):
        send('ui/audio_start', f'id={identifier};seq={segment};bytes={total};text='+quote('中文字幕：链路与感知正常显示。'))
        return wait('ui/audio_status', lambda v: v.get('id') == identifier and v.get('segment') == str(segment) and v.get('rendered') == '1')

    def chunk(identifier, index, pcm, segment=0):
        send('ui/audio_chunk', f'id={identifier};segment={segment};seq={index};data='+base64.b64encode(pcm).decode())

    try:
        caps = wait('ui/capabilities', lambda v: v.get('immersion') == '1', 20)
        assert caps.get('pcm') == '16000', caps; report['capabilities'] = caps
        assert nav('immersion')['immersion'] == '1'; assert nav('volume_20')['volume'] == '20'
        nav('audio_test')
        tone = wait('ui/audio_status', lambda v: v.get('id', '').startswith('tone-') and v.get('done') == '1')
        assert int(tone['played']) == int(tone['received']) == 14400 and not tone['error'] and tone['rendered'] == '1', tone
        report['tone'] = tone; report['checks'].append('short tone: LCD presented, 14400 PCM bytes submitted to I2S')
        # Wrong sequence must fail before any audio reaches the I2S consumer.
        think('order'); start('order', 768); chunk('order', 1, bytes(768))
        error = wait('ui/audio_status', lambda v: v.get('id') == 'order' and v.get('error') == 'invalid_chunk')
        assert error['played'] == '0'; report['checks'].append('out-of-order block rejected before playback')
        # Invalid decoder inputs cannot replace the active answer.
        think('bound'); start('bound', 3072)
        send('ui/assistant_state', 'id=intruder;state=thinking;text=', source='other')
        send('ui/audio_chunk', 'id=bound;segment=0;seq=0;data=AA=A')
        send('ui/audio_start', 'id=bound;seq=0;bytes=1280002;text=oversized')
        chunk('bound', 0, bytes(768)); chunk('bound', 0, bytes(768))
        for index in range(1, 4): chunk('bound', index, bytes(768))
        finished = wait('ui/audio_status', lambda v: v.get('id') == 'bound' and v.get('done') == '1')
        assert finished['received'] == finished['played'] == '3072' and not finished['error'], finished
        # Duplicate segment start preserves completed counters; stale previous-segment chunks are ignored.
        send('ui/audio_start', 'id=bound;seq=0;bytes=3072;text=duplicate')
        duplicate = wait('ui/audio_status', lambda v: v.get('id') == 'bound' and v.get('done') == '1')
        assert duplicate['played'] == '3072'
        start('bound', 768, 1); chunk('bound', 0, bytes(768), 0); chunk('bound', 0, bytes(768), 1)
        next_segment = wait('ui/audio_status', lambda v: v.get('id') == 'bound' and v.get('segment') == '1' and v.get('done') == '1')
        assert next_segment['received'] == next_segment['played'] == '768' and not next_segment['error'], next_segment
        report['checks'].append('wrong source, invalid base64, oversized start rejected; duplicate/stale segment has no replay')
        think('cancel'); start('cancel', 32000)
        for index in range(8): chunk('cancel', index, bytes(768))
        send('ui/audio_cancel', 'id=cancel')
        cancelled = wait('ui/audio_status', lambda v: v.get('id') == 'cancel' and v.get('cancelled') == '1')
        assert int(cancelled['played']) < 32000
        # Late packets after cancellation cannot restart this answer.
        chunk('cancel', 8, bytes(768)); send('ui/audio_start', 'id=cancel;seq=0;bytes=768;text=late')
        think('new'); start('new', 768); chunk('cancel', 9, bytes(768)); chunk('new', 0, bytes(768))
        newest = wait('ui/audio_status', lambda v: v.get('id') == 'new' and v.get('done') == '1')
        assert newest['received'] == newest['played'] == '768' and not newest['error']
        report['checks'].append('cancel flushes queue; late old answer packets cannot restart or contaminate a new answer')
        returned = nav('terminal'); assert returned['immersion'] == '0'
        nav('device'); send('device/query', 'id=device-check;kind=device')
        device = wait('device/query_reply', lambda v: v.get('id') == 'device-check')
        report['device'] = device
        send('device/query', 'id=perception-check;kind=perception')
        report['perception'] = wait('device/query_reply', lambda v: v.get('id') == 'perception-check')
        report['checks'].append('return to five pages and physical device/perception query')
        report['result'] = 'PASS'
        print('PASS physical whale media:', '; '.join(report['checks']), flush=True)
    except Exception as error:
        report['result'] = 'FAIL'; report['error'] = str(error)
        raise
    finally:
        pathlib.Path(args.output).write_text(json.dumps(report, ensure_ascii=False, indent=2), encoding='utf-8')
        board.close(); listener.close()


if __name__ == '__main__': main()
