#include "UITask.h"
#include "../../../../examples/simple_room_server/MyMesh.h"
#include <stdio.h>
#include <string.h>

extern MyMesh the_mesh;

void UITask::begin(NodePrefs* prefs, const char*, const char*, const char*) {
  _prefs = prefs;

  pinMode(_up.pin, INPUT_PULLUP);
  pinMode(_down.pin, INPUT_PULLUP);

  _display->turnOn();
  _dirty = true;
}

bool UITask::pressed(Button& button, uint32_t now) {
  const int value = digitalRead(button.pin);

  if (value != button.raw) {
    button.raw = value;
    button.changed = now;
  }

  if (button.stable != button.raw &&
      uint32_t(now - button.changed) >= 40) {
    button.stable = button.raw;
    return button.stable == LOW;
  }

  return false;
}

void UITask::loop() {
  const uint32_t now = millis();
  static char displayedEnvironment[64] = {};
  char environment[64];
  the_mesh.formatEnvironment(environment, sizeof(environment), true);
  if (strcmp(environment, displayedEnvironment) != 0) {
    snprintf(displayedEnvironment, sizeof(displayedEnvironment), "%s", environment);
    _dirty = true;
  }
  const int count = the_mesh.getDisplayPostCount();
  const PostInfo* latest = the_mesh.getDisplayPost(0);
  const uint32_t newest = latest ? latest->post_timestamp : 0;

  if (newest != _newest) {
    // Preserve the selected post while reading older history.
    if (_age > 0 && _selected != 0) {
      bool found = false;

      for (int age = 0; age < count; ++age) {
        const PostInfo* post = the_mesh.getDisplayPost(age);
        if (post && post->post_timestamp == _selected) {
          _age = age;
          found = true;
          break;
        }
      }

      // If it was overwritten, show the oldest remaining post.
      if (!found) _age = count ? count - 1 : 0;
    }

    _newest = newest;
    _dirty = true;
  }

  const bool up = pressed(_up, now);
  const bool down = pressed(_down, now);

  if (up && _age + 1 < count) {
    ++_age;
    _dirty = true;
  }

  if (down && _age > 0) {
    --_age;
    _dirty = true;
  }

  const PostInfo* selected = the_mesh.getDisplayPost(_age);
  _selected = selected ? selected->post_timestamp : 0;

  // Coalesce changes instead of refreshing for every loop iteration.
  if (_dirty && uint32_t(now - _lastRefresh) >= 1000) {
    render();
    _lastRefresh = millis();
    _dirty = false;
  }
}

void UITask::render() {
  const int LINE_HEIGHT = 10;
  const int TOP = 14;
  const int MAX_ROWS = 12;

  // Leave room for the final character's advance and screen edge.
  const int TEXT_WIDTH = _display->width() - 12;
  const size_t MAX_COLUMNS = 46;

  // 11 rows on the E290: y = 14, 24, ... 114.
  int rows = (_display->height() - TOP) / LINE_HEIGHT;
  if (rows < 1) rows = 1;
  if (rows > MAX_ROWS) rows = MAX_ROWS;

  char lines[MAX_ROWS][96] = {};
  int written = 0;
  const int count = the_mesh.getDisplayPostCount();

  _display->startFrame();
  _display->setColor(UIColor::primary_txt);
  _display->setTextSize(1);

  auto appendLine = [&](const char* text, size_t length) {
    if (length >= sizeof(lines[0])) {
      length = sizeof(lines[0]) - 1;
    }

    char* destination = lines[written % rows];
    memcpy(destination, text, length);
    destination[length] = '\0';
    ++written;
  };

  // Wrap each post independently, from oldest to selected newest.
  for (int age = count - 1; age >= _age; --age) {
    const PostInfo* post = the_mesh.getDisplayPost(age);
    if (!post) continue;

    char message[MAX_POST_TEXT_LEN + 40];
    snprintf(message, sizeof(message), "%s: %s",
             the_mesh.getDisplaySenderName(*post),
             post->text);

    // Normalize CRLF and tabs so they cannot move the cursor.
    char* destination = message;
    for (const char* source = message; *source; ++source) {
      if (*source == '\r') continue;

      unsigned char ch = (unsigned char)*source;
      *destination++ =
          (ch < 32 && ch != '\n') ? ' ' : *source;
    }
    *destination = '\0';

    const char* text = message;

    while (*text) {
      if (*text == '\n') {
        appendLine("", 0);
        ++text;
        continue;
      }

      char candidate[96];
      size_t fit = 0;
      size_t lastSpace = 0;

      // Test each character BEFORE accepting it onto this line.
      while (text[fit] && text[fit] != '\n' &&
             fit < MAX_COLUMNS &&
             fit < sizeof(candidate) - 1) {
        candidate[fit] = text[fit];
        candidate[fit + 1] = '\0';

        if (_display->getTextWidth(candidate) > TEXT_WIDTH) {
          break;
        }

        if (text[fit] == ' ') lastSpace = fit;
        ++fit;
      }

      // Ensure forward progress even for an oversized glyph.
      if (fit == 0) fit = 1;

      size_t take = fit;

      // Prefer a word boundary when more text remains.
      if (text[fit] && text[fit] != '\n' && lastSpace > 0) {
        take = lastSpace;
      }

      appendLine(text, take);
      text += take;

      // Skip only spaces at the wrap boundary.
      while (*text == ' ') ++text;

      // A newline after this line is already represented.
      if (*text == '\n') ++text;
    }
  }

  char environment[64];
  the_mesh.formatEnvironment(
      environment, sizeof(environment), true);

  // Bare number is the retained post count.
  // In history view, +N indicates newer posts.
  char status[96];

  if (_age == 0) {
    snprintf(status, sizeof(status), "%d %s",
             count, environment);
  } else {
    snprintf(status, sizeof(status), "%d +%d %s",
             count, _age, environment);
  }

  const int rightMargin = 12;
  const int statusWidth = _display->getTextWidth(status);

  int statusX =
      _display->width() - rightMargin - statusWidth;
  if (statusX < 0) statusX = 0;

  char title[80];
  snprintf(title, sizeof(title), "%s", _prefs->node_name);

  int availableTitleWidth = statusX - 6;
  if (availableTitleWidth < 0) availableTitleWidth = 0;

  while (strlen(title) &&
         _display->getTextWidth(title) > availableTitleWidth) {
    title[strlen(title) - 1] = '\0';
  }

  _display->setCursor(0, 0);
  _display->print(title);

  _display->setCursor(statusX, 0);
  _display->print(status);
  
  if (written == 0) {
    _display->setCursor(0, TOP);
    _display->print("Waiting for room messages...");
  } else {
    const int visible = written < rows ? written : rows;
    const int first = written - visible;

    for (int row = 0; row < visible; ++row) {
      _display->setCursor(0, TOP + row * LINE_HEIGHT);
      _display->print(lines[(first + row) % rows]);
    }
  }

  // No footer: all remaining vertical space is for messages.
  _display->endFrame();
}
