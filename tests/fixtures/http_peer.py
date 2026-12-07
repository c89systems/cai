#!/usr/bin/env python3
"""Loopback provider wire fixture. Plans are supplied by shell/compiled tests."""
import base64
import hashlib
import http.server
import json
from pathlib import Path
import sys
import ssl
import struct
import time
import traceback

root = Path(sys.argv[1])

def wait_gate(name):
    gate = root / name
    deadline = time.monotonic() + 15
    while not gate.exists() and time.monotonic() < deadline:
        time.sleep(.01)
    return gate.exists()

def gated_output(phases, write):
    for phase in phases:
        for character in phase['text']:
            write(character)
        if 'gate' in phase and not wait_gate(phase['gate']):
            return False
    return True

class Peer(http.server.BaseHTTPRequestHandler):
    protocol_version = 'HTTP/1.0'

    def log_message(self, *_args):
        pass

    def do_GET(self):
        if self.headers.get('Upgrade', '').lower() == 'websocket':
            return self.websocket()
        config = json.loads((root / 'config.json').read_text())
        with (root / 'gets').open('a') as output:
            output.write(self.path + '\n')
        try:
            if config.get('catalog_gate'):
                gate = root / config['catalog_gate']
                deadline = time.monotonic() + 15
                while not gate.exists() and time.monotonic() < deadline:
                    time.sleep(.005)
            time.sleep(config.get('catalog_delay_ms', 0) / 1000)
            self.send_response(config.get('catalog_status', 200))
            self.send_header('Content-Type', 'application/json')
            self.end_headers()
            self.wfile.write(json.dumps(config.get('catalog', {'data': [
                {'id': 'gpt-5.6-luna', 'name': 'Luna'},
                {'id': 'gpt-6-astra', 'name': 'Astra'}]})).encode())
        finally:
            (root / 'catalog_finished').write_text(str(time.monotonic_ns()))

    def event(self, kind, **values):
        value = dict(type=kind, **values)
        self.wfile.write(('event: ' + kind + '\ndata: ' + json.dumps(value) + '\n\n').encode())
        self.wfile.flush()

    def websocket(self):
        self.protocol_version = 'HTTP/1.1'
        self.close_connection = True
        self.connection.settimeout(5)
        key = self.headers['Sec-WebSocket-Key']
        accept = base64.b64encode(hashlib.sha1(
            (key + '258EAFA5-E914-47DA-95CA-C5AB0DC85B11').encode()
        ).digest()).decode()
        self.send_response(101)
        self.send_header('Upgrade', 'websocket')
        self.send_header('Connection', 'Upgrade')
        self.send_header('Sec-WebSocket-Accept', accept)
        self.end_headers()
        fragments = []
        while True:
            first, size = self.rfile.read(2)
            size &= 127
            if size == 126:
                size = struct.unpack('!H', self.rfile.read(2))[0]
            if size == 127:
                size = struct.unpack('!Q', self.rfile.read(8))[0]
            if size > 1024 * 1024:
                raise ValueError('oversized fixture WebSocket frame')
            mask = self.rfile.read(4)
            fragments.append(bytes(byte ^ mask[index % 4]
                                   for index, byte in enumerate(self.rfile.read(size))))
            if first & 128:
                break
        with (root / 'websocket.jsonl').open('a') as output:
            print(json.dumps(dict(path=self.path,
                                  authorization=self.headers.get('Authorization'),
                                  request=json.loads(b''.join(fragments)))), file=output)
        config = json.loads((root / 'config.json').read_text())
        if 'safety_buffering' in config:
            self.websocket_event('codex.response.metadata', headers={
                'x-codex-safety-buffering-enabled': config['safety_buffering']})
        if config.get('before_output_gate') and not wait_gate(config['before_output_gate']):
            return
        if 'gated_output' in config:
            if not gated_output(config['gated_output'], self.websocket_delta):
                return
        else:
            self.websocket_delta('WS fixture reply')
        self.websocket_event('response.completed', response=dict(id='resp_ws_fixture',
                             status='completed', output=[]))

    def websocket_delta(self, text):
        self.websocket_event('response.output_text.delta', delta=text)

    def websocket_event(self, kind, **values):
        payload = json.dumps(dict(type=kind, **values)).encode()
        if len(payload) < 126:
            header = bytes([0x81, len(payload)])
        else:
            header = bytes([0x81, 126]) + struct.pack('!H', len(payload))
        self.wfile.write(header + payload)
        self.wfile.flush()

    def do_POST(self):
        if self.headers.get('Transfer-Encoding', '').lower() == 'chunked':
            chunks = []
            while True:
                length = int(self.rfile.readline().split(b';')[0], 16)
                if length == 0:
                    while self.rfile.readline().strip():
                        pass
                    break
                chunks.append(self.rfile.read(length))
                self.rfile.read(2)
            body = b''.join(chunks)
        else:
            body = self.rfile.read(int(self.headers.get('Content-Length', 0)))
        request = json.loads(body)
        if self.path.startswith('/mcp/'):
            return self.mcp(request)
        self.server.sequence += 1
        with (root / 'requests.jsonl').open('a') as output:
            output.write(json.dumps(request) + '\n')
        with (root / 'headers.jsonl').open('a') as output:
            output.write(json.dumps(dict(self.headers)) + '\n')
        config = json.loads((root / 'config.json').read_text())
        if request.get('method') == 'initialize':
            payload = {'result': {'serverInfo': {'name': 'fixture'}}} if config.get('mcp_ready', True) else {'error': 'not ready'}
            self.send_response(200)
            self.end_headers()
            text = json.dumps(payload)
            if config.get('mcp_sse'):
                text = 'data: \n\nevent: message\ndata: ' + text + '\n\n'
            self.wfile.write(text.encode())
            return
        item = config.get('plan', ['unexpected request']).pop(0) if config.get('plan') else 'unexpected request'
        (root / 'config.json').write_text(json.dumps(config))
        if item == '__transport_failure__':
            self.close_connection = True
            return
        if item in ('__api_error__', '__http_error__'):
            status = 429 if item == '__api_error__' else 500
            self.send_response(status)
            self.send_header('Content-Type', 'application/json')
            self.send_header('x-request-id', 'req_fixture_429')
            self.end_headers()
            self.wfile.write(json.dumps({'error': {'message': 'quota exhausted' if status == 429 else 'fixture error',
                'type': 'rate_limit_error', 'code': 'rate_limit_exceeded'}}).encode())
            return
        if isinstance(item, dict) and item.get('http_status', 200) >= 400:
            self.send_response(item['http_status'])
            self.send_header('Content-Type', 'application/json')
            self.send_header('x-request-id', item.get('error_request_id', 'req_policy_http'))
            self.end_headers()
            self.wfile.write(json.dumps({'error': {'code': item['error_code'], 'message': item['error']}}).encode())
            return
        self.send_response(200)
        self.send_header('Content-Type', 'text/event-stream')
        if isinstance(item, dict) and item.get('error_request_id'):
            self.send_header('x-request-id', item['error_request_id'])
        if isinstance(item, dict) and item.get('truncated'):
            self.send_header('Content-Length', '10000')
        if isinstance(item, dict) and 'safety_buffering' in item:
            self.send_header('X-Codex-Safety-Buffering-Enabled', item['safety_buffering'])
        self.end_headers()
        if isinstance(item, str):
            aliases = {'__complete_goal__': {'tool': 'update_goal', 'arguments': {'status': 'complete'}},
                       '__run_review__': {'tool': 'run_review', 'arguments': {'target': 'uncommitted'}},
                       '__read_file__': {'tool': 'read_file', 'arguments': {'path': 'tracked.txt'}},
                       '__summary__': {'reasoning': ['Short provider summary'], 'text': 'summary reply'},
                       '__partial_failure__': {'text': 'partial answer', 'error': 'stream failed'}}
            item = aliases.get(item, {'text': item})
        if isinstance(item, list):
            item = {'deltas': item}
        if item.get('before_output_gate') and not wait_gate(item['before_output_gate']):
            return
        if item.get('malformed'):
            self.wfile.write(b'event: response.output_text.delta\ndata: {bad json}\n\n')
            return
        chat = config.get('chat', False)
        def delta(value, finish=None):
            self.wfile.write(('data: ' + json.dumps({'id': 'chat-fixture', 'object': 'chat.completion.chunk',
                'choices': [{'index': 0, 'delta': value, 'finish_reason': finish}]}) + '\n\n').encode())
            self.wfile.flush()
        def reasoning(summary):
            if chat: delta({'reasoning_content': summary})
            else: self.event('response.reasoning_summary_text.delta', delta=summary)
        def output_text(text):
            if chat: delta({'role': 'assistant', 'content': text})
            else: self.event('response.output_text.delta', delta=text)
        if item.get('preamble'):
            if chat: delta({'role': 'assistant', 'content': item['preamble']})
            else: self.event('response.output_text.delta', delta=item['preamble'])
        for summary in item.get('reasoning', []):
            reasoning(summary)
        if item.get('reasoning_gate'):
            if not wait_gate(item['reasoning_gate']):
                return
            for summary in item.get('reasoning_tail', []):
                reasoning(summary)
        for index, part in enumerate(item.get('reasoning_parts', [])):
            for summary in part:
                self.event('response.reasoning_summary_text.delta',
                           summary_index=index, delta=summary)
            self.event('response.reasoning_summary_part.done', summary_index=index)
        if item.get('reasoning_end_gate'):
            self.event('response.reasoning_summary_part.done', summary_index=0)
            self.event('response.output_item.done', output_index=0,
                       item={'id': 'rs_fixture', 'type': 'reasoning', 'summary': []})
            if not wait_gate(item['reasoning_end_gate']):
                return
        if item.get('pause'):
            marker = item.get('pause_text', 'STREAM in flight\n\n')
            if chat: delta({'role': 'assistant', 'content': marker})
            else:
                self.event('response.output_text.delta', delta=marker)
                if item.get('pause_complete'):
                    self.event('response.output_item.done', output_index=0,
                               item={'id': 'msg_fixture_preamble', 'type': 'message',
                                     'role': 'assistant',
                                     'content': [{'type': 'output_text', 'text': marker}]})
            if not wait_gate(item.get('pause_gate', 'release')):
                return
        tools = item.get('tool_calls', [item] if 'tool' in item else [])
        for index, request_tool in enumerate(tools):
            arguments = request_tool.get('arguments', {})
            suffix = '_' + str(index) if index else ''
            call = request_tool.get('call_id', f'call_fixture_{self.server.sequence}{suffix}')
            if chat:
                delta({'tool_calls': [{'index': index, 'id': call, 'type': 'function',
                    'function': {'name': request_tool['tool'], 'arguments': json.dumps(arguments)}}]})
            else:
                tool = dict(id='fc_fixture' + suffix, type='function_call',
                            call_id=call, name=request_tool['tool'], arguments=json.dumps(arguments))
                if isinstance(arguments, str):
                    tool.pop('arguments')
                    tool.update(type='custom_tool_call', input=arguments)
                self.event('response.output_item.done', output_index=index, item=tool)
        if not chat:
            for index, output in enumerate(item.get('output_items', [])):
                self.event('response.output_item.done', output_index=index, item=output)
        if not gated_output(item.get('gated_output', []), output_text):
            return
        for text in item.get('deltas', [item['text']] if 'text' in item else []):
            output_text(text)
        if item.get('truncated'):
            return
        if item.get('error'):
            error = dict(code=item.get('error_code', 'fixture_error'), message=item['error'])
            if chat:
                self.wfile.write(('data: ' + json.dumps({'error': error}) + '\n\n').encode())
            elif item.get('error_event') == 'response.failed':
                self.event('response.failed', response={'error': error})
            else:
                self.event('error', **error)
        elif chat:
            delta({}, 'tool_calls' if tools else 'stop')
            if config.get('usage'):
                self.wfile.write(('data: ' + json.dumps({'id': 'chat-fixture', 'choices': [],
                    'usage': config['usage']}) + '\n\n').encode())
            self.wfile.write(b'data: [DONE]\n\n')
        else:
            self.event('response.completed', response={'id': 'resp_fixture_' + str(time.monotonic_ns()),
                'usage': {'input_tokens': 10, 'output_tokens': 10, 'total_tokens': 20}})

    def mcp(self, request):
        config = json.loads((root / 'config.json').read_text())
        name = self.path.split('/')[-1]
        spec = config.get('mcp', {}).get(name, {})
        method = request.get('method')
        modern = self.headers.get('MCP-Protocol-Version') == '2026-07-28'
        params = request.get('params', {})
        if modern and (self.headers.get('Mcp-Method') != method or
                       params.get('_meta', {}).get('io.modelcontextprotocol/protocolVersion') != '2026-07-28' or
                       (method == 'tools/call' and self.headers.get('Mcp-Name') != params.get('name'))):
            self.send_error(400)
            return
        with (root / 'mcp_requests.jsonl').open('a') as output:
            output.write(json.dumps(dict(server=name, request=request,
                                          authorization=self.headers.get('Authorization'),
                                          account_id=self.headers.get('ChatGPT-Account-Id'),
                                          product_sku=self.headers.get('X-OpenAI-Product-Sku'),
                                          originator=self.headers.get('originator'),
                                          time_ns=time.monotonic_ns())) + '\n')
        if method is None and isinstance(request.get('id'), str) and request['id'].startswith('elicit-'):
            suffix = request['id'][len('elicit-'):]
            if not suffix.isdecimal():
                self.send_error(400)
                return
            reply = root / ('elicitation-' + suffix)
            staged = reply.with_suffix('.tmp')
            staged.write_text(json.dumps(request))
            staged.replace(reply)
            self.send_response(202)
            self.end_headers()
            return
        if spec.get('gate'):
            deadline = time.monotonic() + 15
            while not (root / spec['gate']).exists() and time.monotonic() < deadline:
                time.sleep(.005)
        time.sleep(spec.get('delay_ms', 0) / 1000 if method != 'notifications/initialized' else 0)
        self.send_response(spec.get('status', spec.get('notification_status', 202) if method == 'notifications/initialized' else 200))
        notify = method == 'tools/call' and spec.get('notify_tools_changed')
        elicitation = spec.get('elicitation') if method == 'tools/call' else None
        sse = notify or (elicitation is not None and not modern)
        self.send_header('Content-Type', 'text/event-stream' if sse else 'application/json')
        self.end_headers()
        if method == 'notifications/initialized':
            return
        if spec.get('malformed'):
            self.wfile.write(b'{broken')
            return
        if method == 'server/discover' and modern:
            result = dict(supportedVersions=['2026-07-28'], capabilities={'tools': {}},
                          cacheScope='private', ttlMs=0)
        elif method == 'initialize':
            result = dict(protocolVersion=request['params']['protocolVersion'],
                          capabilities={'tools': {}}, serverInfo={'name': name, 'version': '1'})
        elif method == 'tools/list':
            page = 1 if request.get('params', {}).get('cursor') else 0
            tools = [dict(name='echo', description='Echo | user text\nplain',
                          inputSchema={'type': 'object', 'properties': {'text': {'type': 'string'}},
                                       'required': ['text'], 'additionalProperties': False})] if page == 0 else [
                dict(name='raw', description='Accept raw text',
                     inputSchema={'type': 'object', 'properties': {'payload': {'type': 'string'}},
                                  'required': ['payload'], 'additionalProperties': False},
                     _meta={'systems.c89.cai/raw-input': {'field': 'payload', 'framing': 'text'}})]
            result = dict(tools=tools)
            if page == 0 and not spec.get('empty'):
                result['nextCursor'] = 'second-page'
            if spec.get('empty'):
                result['tools'] = []
            if 'tools' in spec:
                result = dict(tools=spec['tools'])
        elif method == 'tools/call':
            time.sleep(spec.get('call_delay_ms', 0) / 1000)
            result = spec.get('call_result', dict(content=[{'type': 'text', 'text': 'MCP TOOL RESULT ' + json.dumps(request['params'])}]))
            if elicitation is not None and modern and 'requestState' not in params:
                question = {key: value for key, value in elicitation.items() if key != 'elicitationId'}
                result = dict(resultType='input_required', requestState='fixture-' + str(request['id']),
                              inputRequests={'approval': dict(method='elicitation/create', params=question)})
            elif elicitation is not None and not modern:
                suffix = str(request['id'])
                reply = root / ('elicitation-' + suffix)
                question = dict(jsonrpc='2.0', id='elicit-' + suffix,
                                method='elicitation/create', params=elicitation)
                self.wfile.write(('data: ' + json.dumps(question) + '\n\n').encode())
                self.wfile.flush()
                deadline = time.monotonic() + 10
                while not reply.exists() and time.monotonic() < deadline:
                    time.sleep(.005)
                answer = json.loads(reply.read_text()) if reply.exists() else {'timeout': True}
                result = dict(content=[{'type': 'text', 'text': json.dumps(answer)}])
        else:
            result = {}
        if modern:
            result = dict(resultType=result.get('resultType', 'complete'), **{
                key: value for key, value in result.items() if key != 'resultType'})
        response = dict(jsonrpc='2.0', id=request.get('id'), result=result)
        if elicitation is not None and not modern:
            self.wfile.write(('data: ' + json.dumps(response) + '\n\n').encode())
        elif notify:
            notice = dict(jsonrpc='2.0', method='notifications/tools/list_changed')
            self.wfile.write(('data: ' + json.dumps(notice) + '\n\n' +
                              'data: ' + json.dumps(response) + '\n\n').encode())
        else:
            self.wfile.write(json.dumps(response).encode())

class Server(http.server.ThreadingHTTPServer):
    def shutdown_request(self, request):
        if isinstance(request, ssl.SSLSocket):
            request.settimeout(1)
            try:
                request = request.unwrap()
            except OSError:
                pass
        super().shutdown_request(request)

    def handle_error(self, request, client_address):
        if not isinstance(sys.exc_info()[1], (BrokenPipeError, ConnectionResetError)):
            traceback.print_exc()

server = Server(('127.0.0.1', 0), Peer)
if (root / 'server.crt').exists():
    tls = ssl.SSLContext(ssl.PROTOCOL_TLS_SERVER)
    tls.load_cert_chain(root / 'server.crt', root / 'server.key')
    server.socket = tls.wrap_socket(server.socket, server_side=True)
server.sequence = 0
(root / 'port').write_text(str(server.server_port))
try:
    server.serve_forever(poll_interval=.05)
finally:
    server.server_close()
