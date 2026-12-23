#include "TodoStore.h"

#include <Logging.h>

#include <algorithm>

void TodoStore::toJson(JsonDocument& doc) const {
  doc["version"] = 1;
  JsonArray arr = doc["items"].to<JsonArray>();
  for (const auto& item : items) {
    JsonObject obj = arr.add<JsonObject>();
    obj["id"] = item.id;
    obj["text"] = item.text;
    obj["done"] = item.done;
    obj["syncedDone"] = item.syncedDone;
    if (item.created) obj["created"] = true;
    if (item.edited) obj["edited"] = true;
  }
}

bool TodoStore::fromJson(JsonVariantConst doc) {
  items.clear();
  JsonArrayConst arr = doc["items"].as<JsonArrayConst>();
  items.reserve(std::min(arr.size(), todo::MAX_ITEMS));
  for (JsonObjectConst obj : arr) {
    if (items.size() >= todo::MAX_ITEMS) break;
    const char* id = obj["id"] | "";
    if (!todo::isValidId(id)) continue;
    todo::Item item;
    item.id = id;
    item.text = obj["text"] | "";
    item.done = obj["done"] | false;
    item.syncedDone = obj["syncedDone"] | item.done;
    item.created = obj["created"] | false;
    item.edited = obj["edited"] | false;
    items.push_back(std::move(item));
  }
  LOG_DBG("TODO", "Loaded %zu to-do items", items.size());
  return true;
}
