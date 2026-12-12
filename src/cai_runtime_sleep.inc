/* Only runtime-owned agents can wait for steering and cancellation. The
 * worker never reads or consumes the owner's editable input queue. */
typedef struct cai_sleep_args {
  long long duration_ms;
} cai_sleep_args;
static const lonejson_field cai_sleep_fields[] = {
    LONEJSON_FIELD_I64_REQ(cai_sleep_args, duration_ms, "duration_ms")};
LONEJSON_MAP_DEFINE(cai_sleep_map, cai_sleep_args, cai_sleep_fields);

static void cai_runtime_wake_sleep_locked(cai_agent_runtime *runtime) {
  /* Steering is claimed only after the tool result is durable. Wake sleep
   * here so the worker can reach that boundary without claiming it early. */
  if (runtime->sleep_waiting &&
      cai_input_queue_has_steering(runtime->input_queue)) {
    runtime->sleep_waiting = 0;
    pthread_cond_broadcast(&runtime->condition);
  }
}

static int cai_runtime_sleep_tool(void *context, const char *arguments,
                                  cai_sink *output, cai_error *error) {
  cai_agent_runtime *runtime = context;
  cai_sleep_args args = {0};
  lonejson_error json_error;
  struct timespec start, now, deadline;
  unsigned long long elapsed = 0;
  long remaining;
  char result[96];
  int rc = 0, cancelled, interrupted, length;

  if (CAI_LJ->parse_cstr(CAI_LJ, &cai_sleep_map, &args, arguments,
                         &json_error) != LONEJSON_STATUS_OK ||
      args.duration_ms < 1 || args.duration_ms > 43200000)
    return cai_set_error(error, CAI_ERR_INVALID,
                         "duration_ms must be an integer from 1 to 43200000");
  if (clock_gettime(CLOCK_MONOTONIC, &start) != 0)
    return cai_set_error(error, CAI_ERR_TRANSPORT, "read sleep clock");

  pthread_mutex_lock(&runtime->lock);
  runtime->sleep_waiting = 1;
  cai_runtime_wakeup_notify_locked(runtime);
  pthread_cond_broadcast(&runtime->condition);
  for (;;) {
    cancelled = runtime->stopping || runtime->turn_cancel_requested;
    interrupted = !runtime->sleep_waiting || runtime->steering_head != NULL;
    if (clock_gettime(CLOCK_MONOTONIC, &now) != 0) {
      rc = EIO;
      break;
    }
    elapsed = cai_runtime_elapsed_ms(start, now);
    if (cancelled || interrupted ||
        elapsed >= (unsigned long long)args.duration_ms)
      break;
    /* The shared condition uses realtime. Recheck elapsed monotonic time
     * after wakeups and bound each timeout to limit clock adjustments. */
    remaining = (long)args.duration_ms - (long)elapsed;
    if (remaining > 60000L)
      remaining = 60000L;
    if (clock_gettime(CLOCK_REALTIME, &deadline) != 0) {
      rc = EIO;
      break;
    }
    deadline.tv_sec += remaining / 1000L;
    deadline.tv_nsec += remaining % 1000L * 1000000L;
    if (deadline.tv_nsec >= 1000000000L) {
      ++deadline.tv_sec;
      deadline.tv_nsec -= 1000000000L;
    }
    rc = pthread_cond_timedwait(&runtime->condition, &runtime->lock, &deadline);
    if (rc != 0 && rc != ETIMEDOUT)
      break;
    rc = 0;
  }
  runtime->sleep_waiting = 0;
  pthread_mutex_unlock(&runtime->lock);
  if (cancelled)
    return cai_set_error(error, CAI_ERR_CANCELLED, "sleep cancelled");
  if (rc != 0)
    return cai_set_error(error, CAI_ERR_TRANSPORT, "sleep wait failed");
  length = snprintf(result, sizeof(result),
                    "{\"elapsed_ms\":%llu,\"interrupted\":%s}", elapsed,
                    interrupted ? "true" : "false");
  return cai_sink_write(output, result, (size_t)length, error);
}

static int cai_runtime_register_sleep(cai_agent_runtime *runtime,
                                      cai_error *error) {
  return cai_agent_register_raw_tool(
      runtime->agent, "sleep",
      "Pause for 1 to 43200000 milliseconds. Steering wakes the current "
      "turn early. Returns elapsed_ms and interrupted.",
      "{\"type\":\"object\",\"properties\":{\"duration_ms\":{\"type\":"
      "\"integer\","
      "\"minimum\":1,\"maximum\":43200000}},\"required\":[\"duration_ms\"],"
      "\"additionalProperties\":false}",
      1, cai_runtime_sleep_tool, runtime, error);
}
