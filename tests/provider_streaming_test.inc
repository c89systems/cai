enum provider_stream_protocol {
  PROVIDER_RESPONSES_SSE,
  PROVIDER_CHAT_SSE,
  PROVIDER_RESPONSES_WS
};

static enum provider_stream_protocol provider_stream_protocol;
static int provider_stream_gate[2];

static int mock_provider_stream_delta(int fd, char character) {
  char data[256];
  if (provider_stream_protocol == PROVIDER_RESPONSES_WS) {
    snprintf(data, sizeof(data),
             "{\"type\":\"response.output_text.delta\",\"delta\":\"%c\"}",
             character);
    return mock_websocket_write_text(fd, data);
  }
  if (provider_stream_protocol == PROVIDER_CHAT_SSE)
    snprintf(data, sizeof(data),
             "data: {\"id\":\"chat_test\",\"choices\":[{\"index\":0,"
             "\"delta\":{\"content\":\"%c\"},\"finish_reason\":null}]}\n\n",
             character);
  else
    snprintf(data, sizeof(data),
             "data: {\"type\":\"response.output_text.delta\","
             "\"delta\":\"%c\"}\n\n",
             character);
  return mock_write_all(fd, data, strlen(data));
}

static void mock_provider_stream_child(int port_fd) {
  static const char sse_headers[] =
      "HTTP/1.1 200 OK\r\nContent-Type: text/event-stream\r\n"
      "Connection: close\r\n\r\n";
  static const char responses_done[] =
      "{\"type\":\"response.completed\",\"response\":{\"id\":\"resp_test\"}}";
  static const char chat_done[] =
      "data: {\"id\":\"chat_test\",\"choices\":[{\"index\":0,"
      "\"delta\":{},\"finish_reason\":\"stop\"}]}\n\ndata: [DONE]\n\n";
  char request[8192], signal_byte, done[128];
  int server, client, rc;

  close(provider_stream_gate[1]);
  signal(SIGALRM, mock_child_timeout_handler);
  alarm(5U);
  if (mock_websocket_listen_and_publish_port(port_fd, &server) != 0)
    _exit(2);
  if (provider_stream_protocol == PROVIDER_RESPONSES_WS) {
    if (mock_websocket_accept_openai_request(server, &client, request,
                                             sizeof(request)) != 0 ||
        mock_websocket_read_text(client, request, sizeof(request)) != 0 ||
        strstr(request, "\"type\":\"response.create\"") == NULL)
      _exit(3);
  } else {
    client = mock_accept_with_deadline(server);
    if (client < 0 || mock_set_socket_deadline(client) != 0 ||
        mock_read_request(client, request, sizeof(request)) != 0 ||
        strstr(request, "\"stream\":true") == NULL ||
        mock_write_all(client, sse_headers, sizeof(sse_headers) - 1U) != 0)
      _exit(3);
  }
  if (mock_provider_stream_delta(client, 'A') != 0 ||
      read(provider_stream_gate[0], &signal_byte, 1U) != 0 ||
      mock_provider_stream_delta(client, 'B') != 0)
    _exit(4);
  if (provider_stream_protocol == PROVIDER_RESPONSES_WS)
    rc = mock_websocket_write_text(client, responses_done);
  else if (provider_stream_protocol == PROVIDER_CHAT_SSE)
    rc = mock_write_all(client, chat_done, sizeof(chat_done) - 1U);
  else {
    snprintf(done, sizeof(done), "data: %s\n\n", responses_done);
    rc = mock_write_all(client, done, strlen(done));
  }
  close(client);
  close(server);
  close(provider_stream_gate[0]);
  _exit(rc == 0 ? 0 : 5);
}

static int release_provider_stream(void *context, const char *item_id,
                                   int output_index,
                                   const lonejson_spooled *delta,
                                   cai_error *error) {
  stream_output_state *output = context;
  int rc =
      test_stream_output_delta(output, item_id, output_index, delta, error);
  if (rc == CAI_OK && output->delta_count == 1) {
    if (strcmp(output->delta, "A") != 0)
      return cai_set_error(error, CAI_ERR_PROTOCOL, "expected the first delta");
    close(provider_stream_gate[1]);
    provider_stream_gate[1] = -1;
  }
  return rc;
}

static void test_provider_streaming(test_state *state) {
  static const char *const names[] = {"responses_sse", "chat_sse",
                                      "responses_websocket"};
  int protocol;
  for (protocol = PROVIDER_RESPONSES_SSE; protocol <= PROVIDER_RESPONSES_WS;
       protocol++) {
    const char *name = names[protocol];
    websocket_mock_server server;
    cai_client_config config;
    cai_response_create_params *params = NULL;
    cai_client *client = NULL;
    cai_stream_sinks sinks;
    stream_output_state output = {0};
    cai_error error;
    char ws_url[128];
    int rc;

    provider_stream_protocol = (enum provider_stream_protocol)protocol;
    if (pipe(provider_stream_gate) != 0) {
      test_fail(state, name, "create provider release pipe");
      continue;
    }
    rc = websocket_mock_server_open_child(state, name,
                                          mock_provider_stream_child, &server);
    close(provider_stream_gate[0]);
    if (rc != 0) {
      close(provider_stream_gate[1]);
      continue;
    }
    cai_error_init(&error);
    cai_client_config_init(&config);
    config.api_key = "mock-key";
    config.base_url = server.base_url;
    config.timeout_ms = 2500L;
    if (protocol == PROVIDER_RESPONSES_WS) {
      snprintf(ws_url, sizeof(ws_url), "ws%s", server.base_url + 4);
      config.base_url = ws_url;
    } else if (protocol == PROVIDER_CHAT_SSE) {
      config.api_protocol = CAI_API_PROTOCOL_CHAT_COMPLETIONS;
      config.chat_max_attempts = 1U;
    }
    rc = cai_client_open(&config, &client, &error);
    if (rc == CAI_OK)
      rc = cai_response_create_params_new(&params, &error);
    if (rc == CAI_OK)
      rc = params->set_model(params, CAI_MODEL_GPT_5_NANO, &error);
    if (rc == CAI_OK)
      rc = params->add_text(params, "user", "stream text", &error);
    if (rc == CAI_OK) {
      cai_stream_sinks_init(&sinks);
      sinks.output_text_delta = release_provider_stream;
      sinks.output_text_context = &output;
      rc = cai_client_stream_response_with_id(client, params, &sinks, NULL,
                                              NULL, &error);
    }
    expect_int(state, name, rc, CAI_OK);
    expect_int(state, name, output.delta_count, 2);
    expect_str(state, name, output.delta, "AB");
    if (provider_stream_gate[1] >= 0)
      close(provider_stream_gate[1]);
    cai_response_create_params_destroy(params);
    cai_client_close(client);
    cai_error_cleanup(&error);
    expect_child_exit(state, name, server.pid, &server.child_status);
  }
}
