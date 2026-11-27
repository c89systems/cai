/** @file Contextual patches for the generated agent configuration. */
#define _POSIX_C_SOURCE 200809L
#include "config_patch.h"
#include "error.h"
#include <ctype.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

static const char patch_header[] = "CAI INI patch\n";
static const uint64_t identity_seed = UINT64_C(14695981039346656037);

/* Each hunk starts with six little-endian 64-bit values: its two neighboring
 * anchors, number of removed anchors, byte counts for the private addition
 * and its optional masked view, and the scope required by bare assignments.
 * Removed anchors and the added bytes follow. Untouched template lines are
 * recovered from the current generator. */
#define HUNK_HEADER_SIZE 48U

typedef struct line {
  const char *text;
  size_t length, assignment_end;
  uint64_t identity, setting, scope;
  int assignment;
} line;

typedef struct lines {
  line *items;
  size_t count;
} lines;

static int append(void *context, const void *bytes, size_t count,
                  cai_error *error) {
  cai_cli_config_text *text = context;
  size_t needed, capacity;
  char *grown;
  if (count == 0U)
    return CAI_OK;
  if (count > SIZE_MAX - text->length - 1U)
    return cai_cli_error(error, CAI_ERR_LIMIT, "agent configuration too large");
  needed = text->length + count + 1U;
  if (needed > text->capacity) {
    capacity = text->capacity != 0U ? text->capacity : 4096U;
    while (capacity < needed && capacity <= SIZE_MAX / 2U)
      capacity *= 2U;
    if (capacity < needed)
      capacity = needed;
    grown = realloc(text->data, capacity);
    if (grown == NULL)
      return cai_cli_error(error, CAI_ERR_NOMEM, "grow agent configuration");
    text->data = grown;
    text->capacity = capacity;
  }
  memcpy(text->data + text->length, bytes, count);
  text->length += count;
  text->data[text->length] = '\0';
  return CAI_OK;
}

int cai_cli_config_text_sink(cai_cli_config_text *text, cai_sink **out,
                             cai_error *error) {
  cai_sink_callbacks callbacks = {0};
  callbacks.context = text;
  callbacks.write = append;
  return cai_sink_from_callbacks(&callbacks, out, error);
}

typedef struct text_reader {
  const char *data;
  size_t length, offset;
  char *owned;
} text_reader;

static size_t read_text(void *context, void *bytes, size_t count,
                        cai_error *error) {
  text_reader *reader = context;
  size_t left = reader->length - reader->offset;
  (void)error;
  if (count > left)
    count = left;
  if (count != 0U)
    memcpy(bytes, reader->data + reader->offset, count);
  reader->offset += count;
  return count;
}

static int reset_text(void *context, cai_error *error) {
  text_reader *reader = context;
  (void)error;
  reader->offset = 0U;
  return CAI_OK;
}

static void close_reader(void *context) {
  text_reader *reader = context;
  free(reader->owned);
  free(reader);
}

static int text_source(const cai_cli_config_text *text, char *owned,
                       cai_source **out, cai_error *error) {
  text_reader *reader = calloc(1U, sizeof(*reader));
  cai_source_callbacks callbacks = {0};
  int rc;
  if (reader == NULL) {
    free(owned);
    return cai_cli_error(error, CAI_ERR_NOMEM, "read agent configuration text");
  }
  reader->data = text->data;
  reader->length = text->length;
  reader->owned = owned;
  callbacks.context = reader;
  callbacks.read = read_text;
  callbacks.reset = reset_text;
  callbacks.close = close_reader;
  rc = cai_source_from_callbacks(&callbacks, out, error);
  if (rc != CAI_OK)
    close_reader(reader);
  return rc;
}

int cai_cli_config_text_source(const cai_cli_config_text *text,
                               cai_source **out, cai_error *error) {
  return text_source(text, NULL, out, error);
}

int cai_cli_config_text_take_source(cai_cli_config_text *text, cai_source **out,
                                    cai_error *error) {
  int rc = text_source(text, text->data, out, error);
  memset(text, 0, sizeof(*text));
  return rc;
}

int cai_cli_config_text_read(cai_cli_config_text *text, cai_source *source,
                             cai_error *error) {
  cai_sink *sink = NULL;
  int rc = cai_cli_config_text_sink(text, &sink, error);
  if (rc == CAI_OK)
    rc = cai_source_copy_to_sink(source, sink, error);
  cai_sink_close(sink);
  return rc;
}

static uint64_t hash(uint64_t seed, const char *p, size_t n) {
  while (n-- != 0U) {
    seed ^= (unsigned char)*p++;
    seed *= UINT64_C(1099511628211);
  }
  return seed;
}

static int split(const cai_cli_config_text *text, lines *out,
                 cai_error *error) {
  size_t start = 0U, i, j = 0U;
  for (i = 0U; i < text->length; ++i)
    out->count += text->data[i] == '\n' || i + 1U == text->length;
  if (out->count == 0U)
    return CAI_OK;
  out->items = calloc(out->count, sizeof(*out->items));
  if (out->items == NULL)
    return cai_cli_error(error, CAI_ERR_NOMEM,
                         "index agent configuration lines");
  for (i = 0U; i < text->length; ++i) {
    if (text->data[i] == '\n' || i + 1U == text->length) {
      line *entry = &out->items[j++];
      entry->text = text->data + start;
      entry->length = i + 1U - start;
      entry->identity = hash(identity_seed, entry->text, entry->length);
      start = i + 1U;
    }
  }
  return CAI_OK;
}

static int same_line(const line *a, const line *b) {
  return a->identity == b->identity && a->length == b->length &&
         memcmp(a->text, b->text, a->length) == 0;
}

static int same_bytes(const line *a, const line *b) {
  return a->length == b->length && memcmp(a->text, b->text, a->length) == 0;
}

/* Each row holds the LCS lengths for every possible split of b. The backward
 * pass walks both ranges in reverse. Recurse only after freeing the rows. */
static void lcs_row(const line *a, size_t n, const line *b, size_t m,
                    int reverse, size_t *row) {
  size_t i, j;
  for (i = 0U; i < n; ++i) {
    size_t diagonal = 0U;
    const line *left = &a[reverse ? n - i - 1U : i];
    for (j = 0U; j < m; ++j) {
      size_t above = row[j + 1U];
      const line *right = &b[reverse ? m - j - 1U : j];
      if (same_line(left, right))
        row[j + 1U] = diagonal + 1U;
      else if (row[j] > above)
        row[j + 1U] = row[j];
      diagonal = above;
    }
  }
}

static int align(const line *a, size_t n, const line *b, size_t m,
                 size_t offset, size_t *matches, cai_error *error) {
  size_t middle, split_at = 0U, best = 0U, i, *front, *back;
  int rc;
  while (n != 0U && m != 0U && same_line(a, b)) {
    *matches++ = offset++;
    ++a;
    ++b;
    --n;
    --m;
  }
  while (n != 0U && m != 0U && same_line(&a[n - 1U], &b[m - 1U]))
    matches[--n] = offset + --m;
  if (n == 0U || m == 0U)
    return CAI_OK;
  if (n == 1U) {
    for (i = 0U; i < m; ++i) {
      if (same_line(a, &b[i])) {
        matches[0] = offset + i;
        break;
      }
    }
    return CAI_OK;
  }
  middle = n / 2U;
  front = calloc(m + 1U, sizeof(*front));
  back = calloc(m + 1U, sizeof(*back));
  if (front == NULL || back == NULL) {
    free(front);
    free(back);
    return cai_cli_error(error, CAI_ERR_NOMEM, "compare configuration lines");
  }
  lcs_row(a, middle, b, m, 0, front);
  lcs_row(a + middle, n - middle, b, m, 1, back);
  for (i = 0U; i <= m; ++i) {
    if (front[i] + back[m - i] > best) {
      best = front[i] + back[m - i];
      split_at = i;
    }
  }
  free(front);
  free(back);
  if (best == 0U)
    return CAI_OK;
  rc = align(a, middle, b, split_at, offset, matches, error);
  return rc == CAI_OK
             ? align(a + middle, n - middle, b + split_at, m - split_at,
                     offset + split_at, matches + middle, error)
             : rc;
}

static int match_lines(const lines *a, const lines *b, size_t **out,
                       cai_error *error) {
  size_t i;
  *out = calloc(a->count + 1U, sizeof(**out));
  if (*out == NULL)
    return cai_cli_error(error, CAI_ERR_NOMEM, "allocate configuration diff");
  for (i = 0U; i < a->count; ++i)
    (*out)[i] = SIZE_MAX;
  (*out)[a->count] = b->count;
  return align(a->items, a->count, b->items, b->count, 0U, *out, error);
}

static size_t span(const lines *text, size_t begin, size_t end) {
  return begin == end
             ? 0U
             : (size_t)(text->items[end - 1U].text +
                        text->items[end - 1U].length - text->items[begin].text);
}

static uint64_t section_at(const char *p, size_t size) {
  const char *end = p + size, *name, *finish;
  while (p < end && isspace((unsigned char)*p))
    ++p;
  if (p == end || *p != '[')
    return 0U;
  name = p + 1U;
  finish = memchr(name, ']', (size_t)(end - name));
  if (finish == NULL)
    return 0U;
  while (name < finish && isspace((unsigned char)*name))
    ++name;
  while (finish > name && isspace((unsigned char)finish[-1]))
    --finish;
  return hash(identity_seed, name, (size_t)(finish - name));
}

/* Identical lines in different INI sections have different meanings.
 * A masked line only carries private bytes within its original scope. */
static void scope_editor(lines *text) {
  uint64_t section = identity_seed;
  size_t i;
  for (i = 0U; i < text->count; ++i) {
    line *entry = &text->items[i];
    const char *p = entry->text, *end = p + entry->length, *key;
    uint64_t heading = section_at(p, entry->length);
    int commented = 0;
    if (heading != 0U)
      section = heading;
    entry->scope = section;
    entry->identity ^= section;
    while (p < end && (*p == '#' || *p == ';' || isspace((unsigned char)*p))) {
      commented |= *p == '#' || *p == ';';
      ++p;
    }
    key = p;
    while (p < end &&
           (isalnum((unsigned char)*p) || *p == '_' || *p == '-' || *p == '.'))
      ++p;
    if (p != key) {
      uint64_t id = hash(section, key, (size_t)(p - key));
      while (p < end && isspace((unsigned char)*p))
        ++p;
      if (p < end && *p == '=') {
        entry->setting = id;
        entry->assignment = !commented;
        entry->assignment_end = (size_t)(p - entry->text) + 1U;
      }
    }
  }
}

static int edited_masked_line(const lines *after, const line *before) {
  size_t i;
  for (i = 0U; i < after->count; ++i)
    if (after->items[i].assignment &&
        after->items[i].setting == before->setting)
      return 1;
  return 0;
}

int cai_cli_config_patch_edit(const cai_cli_config_text *full,
                              const cai_cli_config_text *shown,
                              const cai_cli_config_text *edited,
                              cai_cli_config_text *out, cai_error *error) {
  lines private = {0}, before = {0}, after = {0};
  size_t *matches = NULL, i, consumed = 0U;
  int rc;
  if (full == shown)
    return append(out, edited->data, edited->length, error);
  rc = split(full, &private, error);
  if (rc == CAI_OK)
    rc = split(shown, &before, error);
  if (rc == CAI_OK)
    rc = split(edited, &after, error);
  if (rc == CAI_OK && private.count != before.count)
    rc = cai_cli_error(error, CAI_ERR_INVALID, "invalid editor projection");
  if (rc == CAI_OK) {
    scope_editor(&before);
    scope_editor(&after);
    rc = match_lines(&before, &after, &matches, error);
  }
  for (i = 0U; rc == CAI_OK && i <= before.count; ++i) {
    if (matches[i] == SIZE_MAX) {
      if (!same_bytes(&private.items[i], &before.items[i]) &&
          !edited_masked_line(&after, &before.items[i]))
        rc = cai_cli_error(error, CAI_ERR_INVALID,
                           "use --include-credentials to change or remove a "
                           "masked credential line");
      continue;
    }
    if (consumed < matches[i])
      rc = append(out, after.items[consumed].text,
                  span(&after, consumed, matches[i]), error);
    if (rc == CAI_OK && i < before.count)
      rc = append(out, private.items[i].text, private.items[i].length, error);
    consumed = matches[i] + 1U;
  }
  free(matches);
  free(after.items);
  free(before.items);
  free(private.items);
  return rc;
}

static int compare_setting(const void *left, const void *right) {
  uint64_t a = *(const uint64_t *)left, b = *(const uint64_t *)right;
  return a < b ? -1 : a != b;
}

/* For a previously masked field that changed after losing its credential
 * reference, hide its entire RHS. Its exact text survives in the private view.
 */
static int mask_assignment(cai_cli_config_text *out, const line *entry,
                           cai_error *error) {
  size_t end = entry->length;
  int rc = CAI_OK;
  if (end != 0U && entry->text[end - 1U] == '\n')
    --end;
  if (end != 0U && entry->text[end - 1U] == '\r')
    --end;
  if (entry->assignment)
    rc = append(out, "# ", 2U, error);
  if (rc == CAI_OK)
    rc = append(out, entry->text, entry->assignment_end, error);
  if (rc == CAI_OK)
    rc = append(out, " \"\"", 3U, error);
  if (rc == CAI_OK)
    rc = append(out, entry->text + end, entry->length - end, error);
  return rc;
}

int cai_cli_config_patch_mask(const cai_cli_config_text *old_full,
                              const cai_cli_config_text *old_mask,
                              const cai_cli_config_text *full,
                              const cai_cli_config_text *mask,
                              cai_cli_config_text *out, cai_error *error) {
  lines before = {0}, was_masked = {0}, after = {0}, masked = {0};
  size_t *matches = NULL, i, j = 0U;
  uint64_t *masked_settings = NULL;
  size_t masked_count = 0U;
  int rc = split(old_full, &before, error);
  if (rc == CAI_OK)
    rc = split(old_mask, &was_masked, error);
  if (rc == CAI_OK)
    rc = split(full, &after, error);
  if (rc == CAI_OK)
    rc = split(mask, &masked, error);
  if (rc == CAI_OK &&
      (before.count != was_masked.count || after.count != masked.count))
    rc = cai_cli_error(error, CAI_ERR_INVALID, "invalid credential projection");
  if (rc == CAI_OK) {
    scope_editor(&before);
    scope_editor(&after);
    rc = match_lines(&before, &after, &matches, error);
  }
  if (rc == CAI_OK && before.count != 0U) {
    masked_settings = calloc(before.count, sizeof(*masked_settings));
    if (masked_settings == NULL)
      rc = cai_cli_error(error, CAI_ERR_NOMEM, "track masked settings");
  }
  for (i = 0U; rc == CAI_OK && i < before.count; ++i) {
    if (before.items[i].setting != 0U &&
        !same_bytes(&before.items[i], &was_masked.items[i]))
      masked_settings[masked_count++] = before.items[i].setting;
  }
  if (masked_count > 1U)
    qsort(masked_settings, masked_count, sizeof(*masked_settings),
          compare_setting);
  for (i = 0U; rc == CAI_OK && i < after.count; ++i) {
    const line *view = &masked.items[i];
    const line *entry = &after.items[i];
    while (j < before.count && (matches[j] == SIZE_MAX || matches[j] < i))
      ++j;
    if (same_bytes(view, entry)) {
      if (matches[j] == i)
        view = &was_masked.items[j];
      else if (entry->setting != 0U && masked_count != 0U &&
               bsearch(&entry->setting, masked_settings, masked_count,
                       sizeof(*masked_settings), compare_setting) != NULL) {
        rc = mask_assignment(out, entry, error);
        continue;
      }
    }
    rc = append(out, view->text, view->length, error);
  }
  free(masked_settings);
  free(matches);
  free(masked.items);
  free(after.items);
  free(was_masked.items);
  free(before.items);
  return rc;
}

/* The generator emits one heading per scope and one assignment per field.
 * Identify those lines by section/key so edits follow changes to the default
 * value, wording or position. Anchor surrounding template prose to the next
 * heading or field. */
static void anchor_defaults(lines *base) {
  uint64_t section = identity_seed, next = identity_seed;
  size_t i, blanks = 0U, prose = 0U;
  for (i = 0U; i < base->count; ++i) {
    line *entry = &base->items[i];
    const char *p = entry->text, *end = p + entry->length, *key;
    entry->identity = 0U;
    while (p < end && isspace((unsigned char)*p))
      ++p;
    if (p < end && *p == '#') {
      ++p;
      while (p < end && isspace((unsigned char)*p))
        ++p;
    }
    if (p < end && *p == '[') {
      key = memchr(p, ']', (size_t)(end - p));
      if (key != NULL)
        section = entry->identity =
            hash(identity_seed, p, (size_t)(key - p + 1));
    } else {
      key = p;
      while (p < end && (isalnum((unsigned char)*p) || *p == '_' || *p == '-' ||
                         *p == '.'))
        ++p;
      if (p == key)
        continue;
      entry->identity = hash(section, key, (size_t)(p - key));
      while (p < end && isspace((unsigned char)*p))
        ++p;
      if (p == end || *p != '=')
        entry->identity = 0U;
    }
  }
  for (i = base->count; i != 0U; --i) {
    line *entry = &base->items[i - 1U];
    if (entry->identity != 0U) {
      next = entry->identity;
      blanks = prose = 0U;
    } else {
      const char *p = entry->text, *end = p + entry->length;
      while (p < end && isspace((unsigned char)*p))
        ++p;
      entry->identity =
          next ^ (p == end ? UINT64_C(11400714819323198485) * ++blanks
                           : UINT64_C(7046029254386353131) * ++prose);
    }
  }
}

static int write_number(cai_sink *sink, uint64_t number, cai_error *error) {
  unsigned char bytes[8];
  size_t i;
  for (i = 0U; i < sizeof(bytes); ++i) {
    bytes[i] = (unsigned char)number;
    number >>= 8U;
  }
  return cai_sink_write(sink, bytes, sizeof(bytes), error);
}

static int write_hunk(cai_sink *sink, const lines *base, size_t start,
                      size_t end, const lines *full, const lines *mask,
                      size_t begin, size_t finish, cai_error *error) {
  const size_t full_size = span(full, begin, finish);
  size_t mask_size = span(mask, begin, finish), i;
  uint64_t scope = 0U;
  int rc;
  if (full_size == mask_size &&
      (full_size == 0U || memcmp(full->items[begin].text,
                                 mask->items[begin].text, full_size) == 0))
    mask_size = 0U;
  for (i = begin; i < finish; ++i) {
    const line *entry = &full->items[i];
    if (section_at(entry->text, entry->length) != 0U)
      break;
    if (entry->assignment) {
      scope = entry->scope;
      break;
    }
  }
  rc = write_number(sink, start != 0U ? base->items[start - 1U].identity : 0U,
                    error);
  if (rc == CAI_OK)
    rc = write_number(
        sink, end < base->count ? base->items[end].identity : UINT64_MAX,
        error);
  if (rc == CAI_OK)
    rc = write_number(sink, end - start, error);
  if (rc == CAI_OK)
    rc = write_number(sink, full_size, error);
  if (rc == CAI_OK)
    rc = write_number(sink, mask_size, error);
  if (rc == CAI_OK)
    rc = write_number(sink, scope, error);
  for (i = start; rc == CAI_OK && i < end; ++i)
    rc = write_number(sink, base->items[i].identity, error);
  if (rc == CAI_OK && full_size != 0U)
    rc = cai_sink_write(sink, full->items[begin].text, full_size, error);
  if (rc == CAI_OK && mask_size != 0U)
    rc = cai_sink_write(sink, mask->items[begin].text, mask_size, error);
  return rc;
}

int cai_cli_config_patch_write(const cai_cli_config_text *defaults,
                               const cai_cli_config_text *edited,
                               const cai_cli_config_text *masked,
                               cai_sink *sink, cai_error *error) {
  lines base = {0}, full = {0}, mask = {0};
  size_t *matches = NULL, i, begin = 0U, start = 0U;
  int rc = split(defaults, &base, error);
  if (rc == CAI_OK)
    rc = split(edited, &full, error);
  if (rc == CAI_OK)
    rc = split(masked, &mask, error);
  if (rc == CAI_OK && full.count != mask.count)
    rc =
        cai_cli_error(error, CAI_ERR_INVALID, "invalid agent patch projection");
  if (rc == CAI_OK) {
    scope_editor(&base);
    scope_editor(&full);
    rc = match_lines(&base, &full, &matches, error);
  }
  if (rc == CAI_OK) {
    anchor_defaults(&base);
    rc = cai_sink_write(sink, patch_header, sizeof(patch_header) - 1U, error);
  }
  for (i = 0U; rc == CAI_OK && i <= base.count; ++i) {
    if (matches[i] == SIZE_MAX)
      continue;
    if (i != start || matches[i] != begin)
      rc = write_hunk(sink, &base, start, i, &full, &mask, begin, matches[i],
                      error);
    start = i + 1U;
    begin = matches[i] + 1U;
  }
  free(matches);
  free(mask.items);
  free(full.items);
  free(base.items);
  return rc;
}

typedef struct replay_hunk {
  const char *full, *masked;
  size_t full_size, masked_size, position, order;
  uint64_t scope;
  int conflict;
} replay_hunk;

static uint64_t number_at(const char *data) {
  uint64_t number = 0U;
  size_t i;
  for (i = 8U; i != 0U; --i)
    number = (number << 8U) | (unsigned char)data[i - 1U];
  return number;
}

static size_t locate(const lines *base, uint64_t id) {
  size_t i, match = SIZE_MAX;
  for (i = 0U; i < base->count; ++i) {
    if (base->items[i].identity == id) {
      if (match != SIZE_MAX)
        return SIZE_MAX;
      match = i;
    }
  }
  return match;
}

static int read_hunk(const lines *base, const char **data, size_t *left,
                     unsigned char *remove, replay_hunk *hunk,
                     cai_error *error) {
  const char *p = *data;
  uint64_t before, after, drops, full_size, mask_size;
  size_t first = SIZE_MAX, previous = SIZE_MAX, i;
  if (*left < HUNK_HEADER_SIZE)
    goto malformed;
  before = number_at(p);
  after = number_at(p + 8U);
  drops = number_at(p + 16U);
  full_size = number_at(p + 24U);
  mask_size = number_at(p + 32U);
  hunk->scope = number_at(p + 40U);
  p += HUNK_HEADER_SIZE;
  *left -= HUNK_HEADER_SIZE;
  if (drops > *left / 8U || full_size > *left - (size_t)drops * 8U ||
      mask_size > *left - (size_t)drops * 8U - (size_t)full_size)
    goto malformed;
  for (i = 0U; i < (size_t)drops; ++i) {
    size_t at = locate(base, number_at(p + 8U * i));
    if (at == SIZE_MAX || (i != 0U && at <= previous) || remove[at]) {
      hunk->conflict = 1;
      break;
    }
    if (i == 0U)
      first = at;
    previous = at;
  }
  hunk->position = first;
  if (first == SIZE_MAX) {
    size_t a = before != 0U ? locate(base, before) : SIZE_MAX;
    size_t b = after != UINT64_MAX ? locate(base, after) : base->count;
    if ((a != SIZE_MAX && b != SIZE_MAX && a >= b) ||
        (a == SIZE_MAX && b == SIZE_MAX && before != 0U))
      hunk->conflict = 1;
    if (after == UINT64_MAX)
      hunk->position = base->count;
    else if (a != SIZE_MAX)
      hunk->position = a + 1U;
    else
      hunk->position = b != SIZE_MAX ? b : 0U;
  }
  if (!hunk->conflict) {
    for (i = 0U; i < (size_t)drops; ++i) {
      size_t at = locate(base, number_at(p + 8U * i));
      if (at >= base->count)
        goto malformed;
      remove[at] = 1U;
    }
  }
  p += (size_t)drops * 8U;
  hunk->full = p;
  hunk->full_size = (size_t)full_size;
  hunk->masked = mask_size != 0U ? p + full_size : p;
  hunk->masked_size = (size_t)(mask_size != 0U ? mask_size : full_size);
  *data = p + full_size + mask_size;
  *left -= 8U * (size_t)drops + (size_t)full_size + (size_t)mask_size;
  return CAI_OK;
malformed:
  return cai_cli_error(error, CAI_ERR_INVALID, "invalid stored agent patch");
}

static int hunk_order(const void *left, const void *right) {
  const replay_hunk *a = left, *b = right;
  if (a->position != b->position)
    return a->position < b->position ? -1 : 1;
  return a->order < b->order ? -1 : a->order != b->order;
}

/* A formerly final line may need a separator when current defaults add a
 * following line. Keep its original ending whenever it remains at EOF. */
static int append_fragment(cai_cli_config_text *out, const char *bytes,
                           size_t size, cai_error *error) {
  int rc = CAI_OK;
  if (size != 0U && out->length != 0U && out->data[out->length - 1U] != '\n')
    rc = append(out, "\n", 1U, error);
  return rc == CAI_OK ? append(out, bytes, size, error) : rc;
}

int cai_cli_config_copy_name(cai_cli_config_text *text, const char *name,
                             cai_error *error) {
  static const char heading[] = "\n[agent]\n";
  const uint64_t setting = hash(hash(identity_seed, "agent", 5U), "name", 4U);
  cai_cli_config_text copy = {0};
  lines original = {0};
  char assignment[96];
  int length =
      snprintf(assignment, sizeof(assignment), "name = \"%s\"\n", name);
  size_t i;
  int rc, found = 0;
  if (length < 0 || (size_t)length >= sizeof(assignment))
    return cai_cli_error(error, CAI_ERR_INVALID, "invalid agent copy name");
  rc = split(text, &original, error);
  if (rc == CAI_OK)
    scope_editor(&original);
  for (i = 0U; rc == CAI_OK && i < original.count; ++i) {
    const line *entry = &original.items[i];
    if (entry->assignment && entry->setting == setting) {
      rc = append(&copy, assignment, (size_t)length, error);
      found = 1;
    } else {
      rc = append(&copy, entry->text, entry->length, error);
    }
  }
  if (rc == CAI_OK && !found) {
    rc = append_fragment(&copy, heading, sizeof(heading) - 1U, error);
    if (rc == CAI_OK)
      rc = append(&copy, assignment, (size_t)length, error);
  }
  if (rc == CAI_OK) {
    free(text->data);
    *text = copy;
  } else {
    free(copy.data);
  }
  free(original.items);
  return rc;
}

static uint64_t final_scope(uint64_t scope, const char *text, size_t size) {
  const char *end = text + size;
  while (text < end) {
    const char *lf = memchr(text, '\n', (size_t)(end - text));
    const char *next = lf != NULL ? lf + 1U : end;
    uint64_t heading = section_at(text, (size_t)(next - text));
    if (heading != 0U)
      scope = heading;
    text = next;
  }
  return scope;
}

static int patch_conflict(cai_error *error) {
  return cai_cli_error(error, CAI_ERR_INVALID,
                       "agent defaults conflict with a saved edit; resolve "
                       "the marked hunk with --edit-agent");
}

static int emit_hunk(const replay_hunk *hunk, const char *bytes, size_t size,
                     cai_cli_config_text *out, cai_error *error) {
  static const char start[] = "<<<<<<< Saved agent edit needs resolution\n";
  static const char end[] = ">>>>>>> Remove these markers after resolving\n";
  int rc = CAI_OK;
  if (hunk->conflict)
    rc = append_fragment(out, start, sizeof(start) - 1U, error);
  if (rc == CAI_OK)
    rc = append_fragment(out, bytes, size, error);
  if (rc == CAI_OK && hunk->conflict)
    rc = append_fragment(out, end, sizeof(end) - 1U, error);
  return rc;
}

static int emit_section_conflict(const lines *base, size_t index,
                                 cai_cli_config_text *full,
                                 cai_cli_config_text *masked,
                                 cai_error *error) {
  replay_hunk conflict = {0};
  uint64_t scope = base->items[index].scope;
  const char *heading = NULL;
  size_t length = 0U;
  int rc;
  while (index != 0U) {
    const line *candidate = &base->items[--index];
    if (section_at(candidate->text, candidate->length) == scope) {
      heading = candidate->text;
      length = candidate->length;
      break;
    }
  }
  conflict.conflict = 1;
  rc = emit_hunk(&conflict, heading, length, full, error);
  if (rc == CAI_OK && masked != NULL)
    rc = emit_hunk(&conflict, heading, length, masked, error);
  return rc;
}

int cai_cli_config_patch_apply(const cai_cli_config_text *defaults,
                               const cai_cli_config_text *patch, int editing,
                               cai_cli_config_text *full,
                               cai_cli_config_text *masked, cai_error *error) {
  const size_t header = sizeof(patch_header) - 1U;
  const char *p;
  lines base = {0};
  replay_hunk *hunks = NULL;
  unsigned char *remove = NULL;
  size_t left, count = 0U, capacity = 0U, i, j;
  uint64_t scope = identity_seed;
  int rc;
  if (patch->length < header || memcmp(patch->data, patch_header, header) != 0)
    return cai_cli_error(error, CAI_ERR_INVALID, "invalid stored agent patch");
  p = patch->data + header;
  left = patch->length - header;
  rc = split(defaults, &base, error);
  if (rc == CAI_OK) {
    scope_editor(&base);
    anchor_defaults(&base);
    remove = calloc(base.count + 1U, 1U);
    if (remove == NULL)
      rc = cai_cli_error(error, CAI_ERR_NOMEM, "apply agent patch");
  }
  while (rc == CAI_OK && left != 0U) {
    replay_hunk hunk = {0};
    hunk.order = count;
    rc = read_hunk(&base, &p, &left, remove, &hunk, error);
    if (rc != CAI_OK)
      break;
    if (hunk.conflict && !editing) {
      rc = patch_conflict(error);
      break;
    }
    if (count == capacity) {
      size_t next = capacity != 0U ? capacity * 2U : 16U;
      replay_hunk *grown = next > capacity && next <= SIZE_MAX / sizeof(*grown)
                               ? realloc(hunks, next * sizeof(*grown))
                               : NULL;
      if (grown == NULL) {
        rc = cai_cli_error(error, CAI_ERR_NOMEM, "plan agent patch replay");
        break;
      }
      hunks = grown;
      capacity = next;
    }
    hunks[count++] = hunk;
  }
  if (count > 1U)
    qsort(hunks, count, sizeof(*hunks), hunk_order);
  for (i = 0U, j = 0U; rc == CAI_OK && i <= base.count; ++i) {
    while (rc == CAI_OK && j < count && hunks[j].position == i) {
      replay_hunk *hunk = &hunks[j++];
      if (hunk->scope != 0U && hunk->scope != scope) {
        if (!editing) {
          rc = patch_conflict(error);
          break;
        }
        hunk->conflict = 1;
      }
      rc = emit_hunk(hunk, hunk->full, hunk->full_size, full, error);
      if (rc == CAI_OK && masked != NULL)
        rc = emit_hunk(hunk, hunk->masked, hunk->masked_size, masked, error);
      scope = final_scope(scope, hunk->full, hunk->full_size);
    }
    if (rc == CAI_OK && i < base.count && !remove[i]) {
      const line *entry = &base.items[i];
      uint64_t heading = section_at(entry->text, entry->length);
      if (heading != 0U)
        scope = heading;
      if (entry->setting != 0U && scope != entry->scope) {
        if (!editing) {
          rc = patch_conflict(error);
          break;
        }
        rc = emit_section_conflict(&base, i, full, masked, error);
        scope = entry->scope;
      }
      if (rc == CAI_OK)
        rc = append_fragment(full, entry->text, entry->length, error);
      if (rc == CAI_OK && masked != NULL)
        rc = append_fragment(masked, entry->text, entry->length, error);
    }
  }
  free(hunks);
  free(remove);
  free(base.items);
  return rc;
}
