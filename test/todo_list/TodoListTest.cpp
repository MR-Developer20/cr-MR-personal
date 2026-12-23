#include <TodoList.h>
#include <gtest/gtest.h>

#include <algorithm>
#include <string>
#include <vector>

namespace {

todo::Item item(const char* id, const char* text, const bool done, const bool syncedDone) {
  todo::Item i;
  i.id = id;
  i.text = text;
  i.done = done;
  i.syncedDone = syncedDone;
  return i;
}

todo::SnapshotParser::Error parseAll(todo::SnapshotParser& parser, const std::string& text, const size_t piece) {
  parser.reset();
  for (size_t at = 0; at < text.size(); at += piece) {
    if (!parser.feed(text.data() + at, std::min(piece, text.size() - at))) break;
  }
  return parser.finish();
}

}  // namespace

TEST(TodoListTest, ValidatesIds) {
  EXPECT_TRUE(todo::isValidId("a"));
  EXPECT_TRUE(todo::isValidId("Ab-9_zZ"));
  EXPECT_TRUE(todo::isValidId("0123456789abcdef"));
  EXPECT_FALSE(todo::isValidId(""));
  EXPECT_FALSE(todo::isValidId("0123456789abcdefg"));
  EXPECT_FALSE(todo::isValidId("has space"));
  EXPECT_FALSE(todo::isValidId("tab\t"));
}

TEST(TodoListTest, SnapshotRoundTripsInAnyPieceSize) {
  const std::vector<todo::Item> original = {item("a1", "Buy milk", false, false), item("b2", "Café ☕", true, true),
                                            item("c3", "Call Ana", false, false)};
  const std::string text = todo::encodeSnapshot(original);
  for (const size_t piece : {1u, 2u, 7u, 512u}) {
    todo::SnapshotParser parser;
    ASSERT_EQ(parseAll(parser, text, piece), todo::SnapshotParser::Error::None) << piece;
    const auto& parsed = parser.items();
    ASSERT_EQ(parsed.size(), original.size());
    for (size_t i = 0; i < parsed.size(); ++i) {
      EXPECT_EQ(parsed[i].id, original[i].id);
      EXPECT_EQ(parsed[i].text, original[i].text);
      EXPECT_EQ(parsed[i].done, original[i].done);
      EXPECT_EQ(parsed[i].syncedDone, parsed[i].done);
    }
    EXPECT_FALSE(parser.truncated());
  }
}

TEST(TodoListTest, EmptyListIsJustTheHeader) {
  todo::SnapshotParser parser;
  EXPECT_EQ(parseAll(parser, todo::encodeSnapshot({}), 512), todo::SnapshotParser::Error::None);
  EXPECT_TRUE(parser.items().empty());
  EXPECT_EQ(parseAll(parser, "CPTODO 1\nEND 0", 512), todo::SnapshotParser::Error::None);
}

TEST(TodoListTest, AcceptsCrLfAndMissingFinalNewline) {
  todo::SnapshotParser parser;
  ASSERT_EQ(parseAll(parser, "CPTODO 1\r\na\t1\tOne\r\nb\t0\tTwo\r\nEND 2", 3), todo::SnapshotParser::Error::None);
  ASSERT_EQ(parser.items().size(), 2u);
  EXPECT_EQ(parser.items()[0].text, "One");
  EXPECT_TRUE(parser.items()[0].done);
  EXPECT_EQ(parser.items()[1].text, "Two");
}

TEST(TodoListTest, RejectsBadAndNewerHeaders) {
  todo::SnapshotParser parser;
  EXPECT_EQ(parseAll(parser, "hello\na\t0\tx\n", 512), todo::SnapshotParser::Error::BadHeader);
  EXPECT_EQ(parseAll(parser, "CPTODO 2\na\t0\tx\n", 512), todo::SnapshotParser::Error::UnsupportedVersion);
  EXPECT_EQ(parseAll(parser, "", 512), todo::SnapshotParser::Error::Incomplete);
}

TEST(TodoListTest, RequiresAMatchingEndLine) {
  todo::SnapshotParser parser;
  EXPECT_EQ(parseAll(parser, "CPTODO 1\na\t0\tx\n", 512), todo::SnapshotParser::Error::Incomplete);
  EXPECT_FALSE(parser.ended());
  EXPECT_EQ(parseAll(parser, "CPTODO 1\na\t0\tx\nEND 2\n", 512), todo::SnapshotParser::Error::BadEnd);
  EXPECT_EQ(parseAll(parser, "CPTODO 1\na\t0\tx\nEND 1\nb\t0\ty\n", 512), todo::SnapshotParser::Error::BadEnd);
  EXPECT_EQ(parseAll(parser, "CPTODO 1\na\t0\tx\nEND 1\n", 512), todo::SnapshotParser::Error::None);
  EXPECT_TRUE(parser.ended());
}

TEST(TodoListTest, RepeatedChunkIsCaught) {
  // A transfer that delivered one piece twice: the duplicate id is skipped, the count is not.
  const std::string text = "CPTODO 1\na\t0\tx\na\t0\tx\nEND 1\n";
  todo::SnapshotParser parser;
  EXPECT_EQ(parseAll(parser, text, 512), todo::SnapshotParser::Error::BadEnd);
}

TEST(TodoListTest, SkipsMalformedAndDuplicateLines) {
  const std::string text =
      "CPTODO 1\n"
      "ok\t0\tKept\n"
      "\n"
      "bad id\t0\tNo\n"
      "x\t2\tBad state\n"
      "y\t1\n"
      "z1\n"
      "ok\t1\tDuplicate\n"
      "last\t1\tAlso kept\n"
      "END 7\n";
  todo::SnapshotParser parser;
  ASSERT_EQ(parseAll(parser, text, 5), todo::SnapshotParser::Error::None);
  ASSERT_EQ(parser.items().size(), 2u);
  EXPECT_EQ(parser.items()[0].text, "Kept");
  EXPECT_FALSE(parser.items()[0].done);
  EXPECT_EQ(parser.items()[1].id, "last");
}

TEST(TodoListTest, KeepsEmptyTextItems) {
  todo::SnapshotParser parser;
  ASSERT_EQ(parseAll(parser, "CPTODO 1\na\t0\t\nEND 1\n", 512), todo::SnapshotParser::Error::None);
  ASSERT_EQ(parser.items().size(), 1u);
  EXPECT_EQ(parser.items()[0].text, "");
}

TEST(TodoListTest, CutsLongTextAtACharacterBoundary) {
  std::string longText(todo::MAX_TEXT_BYTES - 1, 'a');
  longText += "é";  // two bytes straddling the limit
  longText += std::string(300, 'b');
  todo::SnapshotParser parser;
  ASSERT_EQ(parseAll(parser, "CPTODO 1\nid\t0\t" + longText + "\nnext\t1\tAfter\nEND 2\n", 64),
            todo::SnapshotParser::Error::None);
  ASSERT_EQ(parser.items().size(), 2u);
  EXPECT_EQ(parser.items()[0].text, std::string(todo::MAX_TEXT_BYTES - 1, 'a'));
  EXPECT_EQ(parser.items()[1].text, "After");
}

TEST(TodoListTest, StopsAtMaxItems) {
  std::string text = "CPTODO 1\n";
  for (size_t i = 0; i < todo::MAX_ITEMS + 5; ++i) text += "i" + std::to_string(i) + "\t0\tItem\n";
  text += "END " + std::to_string(todo::MAX_ITEMS + 5) + "\n";
  todo::SnapshotParser parser;
  ASSERT_EQ(parseAll(parser, text, 100), todo::SnapshotParser::Error::None);
  EXPECT_EQ(parser.items().size(), todo::MAX_ITEMS);
  EXPECT_TRUE(parser.truncated());
}

TEST(TodoListTest, RefusesOversizedSnapshots) {
  std::string text = "CPTODO 1\n";
  while (text.size() <= todo::MAX_SNAPSHOT_BYTES) text += "a\t0\t" + std::string(200, 'x') + "\n";
  todo::SnapshotParser parser;
  EXPECT_EQ(parseAll(parser, text, 512), todo::SnapshotParser::Error::TooLarge);
}

TEST(TodoListTest, EncodesOnlyLocalChangesInBoundedMessages) {
  std::vector<todo::Item> items;
  for (int i = 0; i < 40; ++i) {
    const std::string id = "id" + std::to_string(i);
    // Every other item was toggled on the device.
    items.push_back(item(id.c_str(), "t", i % 2 == 0, false));
  }
  size_t next = 0;
  std::string message;
  std::vector<std::string> ids;
  while (todo::encodeChanges(items, next, 64, message)) {
    EXPECT_LE(message.size(), 64u);
    EXPECT_EQ(message.rfind("CPTODO 1\n", 0), 0u);
    size_t at = message.find('\n') + 1;
    while (at < message.size()) {
      const size_t tab = message.find('\t', at);
      ids.push_back(message.substr(at, tab - at));
      EXPECT_EQ(message[tab + 1], '1');
      at = message.find('\n', tab) + 1;
    }
  }
  ASSERT_EQ(ids.size(), 20u);
  EXPECT_EQ(ids.front(), "id0");
  EXPECT_EQ(ids.back(), "id38");
}

TEST(TodoListTest, NoChangesWhenToggledBack) {
  std::vector<todo::Item> items = {item("a", "t", true, true), item("b", "t", false, false)};
  size_t next = 0;
  std::string message;
  EXPECT_FALSE(todo::encodeChanges(items, next, todo::ATT_VALUE_BYTES, message));
}

TEST(TodoListTest, AdoptMarksEverythingSynced) {
  std::vector<todo::Item> local = {item("old", "x", true, false)};
  std::vector<todo::Item> remote = {item("n1", "a", true, false), item("n2", "b", false, true)};
  EXPECT_TRUE(todo::adoptSnapshot(local, std::move(remote), true));
  ASSERT_EQ(local.size(), 2u);
  for (const auto& i : local) EXPECT_FALSE(todo::hasLocalChange(i));
}

TEST(TodoListTest, AdoptDropsDeviceEditsThePhoneTook) {
  std::vector<todo::Item> local = {item("mine", "typed", false, false)};
  local[0].created = true;
  EXPECT_TRUE(todo::adoptSnapshot(local, {item("p1", "phone", false, false)}, true));
  ASSERT_EQ(local.size(), 1u);
  EXPECT_EQ(local[0].id, "p1");
  EXPECT_FALSE(todo::hasLocalEdits(local));
}

TEST(TodoListTest, AdoptKeepsDeviceEditsAnOlderAppCannotTake) {
  std::vector<todo::Item> local = {item("p1", "new text", false, false),
                                   item("gone", "deleted on the phone", false, false),
                                   item("mine", "typed", true, false)};
  local[0].edited = true;
  local[1].edited = true;
  local[2].created = true;
  EXPECT_TRUE(
      todo::adoptSnapshot(local, {item("p0", "other", false, false), item("p1", "old text", true, true)}, false));
  ASSERT_EQ(local.size(), 3u);
  EXPECT_EQ(local[0].id, "p0");
  EXPECT_FALSE(todo::hasLocalEdit(local[0]));
  EXPECT_EQ(local[1].text, "new text");
  EXPECT_TRUE(local[1].done) << "the phone's checkmark is taken";
  EXPECT_TRUE(local[1].edited);
  EXPECT_EQ(local[2].id, "mine");
  EXPECT_TRUE(local[2].created);
  EXPECT_TRUE(todo::hasLocalChange(local[2]));
}

TEST(TodoListTest, AdoptGivesUnsentItemsRoomInAFullList) {
  std::vector<todo::Item> remote;
  for (size_t i = 0; i < todo::MAX_ITEMS; ++i)
    remote.push_back(item(("p" + std::to_string(i)).c_str(), "t", false, false));
  std::vector<todo::Item> local = {item("mine", "typed", false, false)};
  local[0].created = true;
  EXPECT_FALSE(todo::adoptSnapshot(local, std::move(remote), false));
  ASSERT_EQ(local.size(), todo::MAX_ITEMS);
  EXPECT_EQ(local.back().id, "mine");
  EXPECT_EQ(local[local.size() - 2].id, "p48");
}

TEST(TodoListTest, AFullListNeverDropsATextEditedHere) {
  std::vector<todo::Item> remote;
  for (size_t i = 0; i < todo::MAX_ITEMS; ++i)
    remote.push_back(item(("p" + std::to_string(i)).c_str(), "t", false, false));
  std::vector<todo::Item> local = {item("p49", "mine", false, false), item("new", "typed", false, false)};
  local[0].edited = true;
  local[1].created = true;
  EXPECT_FALSE(todo::adoptSnapshot(local, std::move(remote), false));
  ASSERT_EQ(local.size(), todo::MAX_ITEMS);
  EXPECT_EQ(local[47].id, "p47");
  EXPECT_EQ(local[48].id, "p49");
  EXPECT_EQ(local[48].text, "mine");
  EXPECT_EQ(local[49].id, "new");
}

TEST(TodoListTest, EncodesNewItemsAndNewTexts) {
  std::vector<todo::Item> items = {item("a", "synced", false, false), item("b", "Café", false, false),
                                   item("00000000000000ff", "typed", true, false)};
  items[1].edited = true;
  items[2].created = true;
  items[2].edited = true;
  size_t next = 0;
  std::string message;
  ASSERT_TRUE(todo::encodeEdits(items, next, todo::ATT_VALUE_BYTES, message));
  EXPECT_EQ(message, "CPTODO 1\nE\tb\tCafé\nN\t00000000000000ff\t1\ttyped\n");
  EXPECT_FALSE(todo::encodeEdits(items, next, todo::ATT_VALUE_BYTES, message));
}

TEST(TodoListTest, LongEditsFillSeveralMessages) {
  std::vector<todo::Item> items;
  for (int i = 0; i < 10; ++i) {
    items.push_back(
        item(todo::newItemId(items, 1000 + i).c_str(), std::string(todo::MAX_TEXT_BYTES, 'x').c_str(), false, false));
    items.back().created = true;
  }
  size_t next = 0;
  size_t lines = 0;
  std::string message;
  while (todo::encodeEdits(items, next, todo::ATT_VALUE_BYTES, message)) {
    EXPECT_LE(message.size(), todo::ATT_VALUE_BYTES);
    lines += static_cast<size_t>(std::count(message.begin(), message.end(), '\n')) - 1;
  }
  EXPECT_EQ(lines, 10u);
}

TEST(TodoListTest, NewIdsAreHexAndUnused) {
  std::vector<todo::Item> items;
  EXPECT_EQ(todo::newItemId(items, 0x0123456789ABCDEFull), "0123456789abcdef");
  EXPECT_EQ(todo::newItemId(items, 0), "");
  items.push_back(item("0123456789abcdef", "t", false, false));
  EXPECT_EQ(todo::newItemId(items, 0x0123456789ABCDEFull), "");
}

TEST(TodoListTest, LocalTextFitsOneProtocolLine) {
  todo::Item i;
  todo::setLocalText(i, "a\tb\nc");
  EXPECT_EQ(i.text, "a b c");
  todo::setLocalText(i, std::string(todo::MAX_TEXT_BYTES - 1, 'a') + "é");
  EXPECT_EQ(i.text, std::string(todo::MAX_TEXT_BYTES - 1, 'a'));
}
