#pragma once
#include <ArduinoJson.h>
#include <PersistableStore.h>
#include <TodoList.h>

#include <vector>

// The to-do list on the SD card. Loaded only while the to-do screen is open; release()
// gives its memory back when the screen closes.
class TodoStore : public PersistableStore<TodoStore> {
 public:
  static const char* getFilePath() { return "/.crosspoint/todo.json"; }
  void toJson(JsonDocument& doc) const;
  bool fromJson(JsonVariantConst doc);

  std::vector<todo::Item>& getItems() { return items; }
  const std::vector<todo::Item>& getItems() const { return items; }
  void release() { std::vector<todo::Item>().swap(items); }

 private:
  TodoStore() = default;
  friend class PersistableStore<TodoStore>;

  std::vector<todo::Item> items;
};

#define TODO_STORE TodoStore::getInstance()
