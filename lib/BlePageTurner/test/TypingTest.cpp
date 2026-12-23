// The typing screen (Where::Typing): the chosen keyboard's radio, apart from the page turner's.

#include <gtest/gtest.h>

#include <cstring>

#include "Fakes.h"
#include "RadioPolicy.h"
#include "Runtime.h"

namespace {

using bleturner::Config;
using bleturner::Role;
using bleturner::Scene;
using bleturner::Where;
using fake::host;
using fake::radio;

constexpr char REMOTE[] = "7d:de:5c:bd:ae:ca";
constexpr char KEYBOARD[] = "11:22:33:44:55:66";

class TypingTest : public ::testing::Test {
 protected:
  void SetUp() override {
    fake::reset();
    std::strcpy(config.peerAddr, REMOTE);
    std::strcpy(config.keyboardAddr, KEYBOARD);
    bleturner::begin(fake::hostFns(), config);
    radio().queueStarts = true;
  }
  void pass(const Where where, const uint32_t visit = 1) {
    Scene s{};
    s.where = where;
    s.visit = visit;
    s.pageShown = true;
    bleturner::tick(s);
    if (radio().startQueued) {
      radio().runStart();
      bleturner::tick(s);
    }
  }
  void link(const char* addr) {
    radio().connected = true;
    radio().addr = addr;
  }
  void press(const char ch, const uint8_t usage) {
    bleturner::port::KeyPress key;
    key.ch = ch;
    key.keycode = usage;
    radio().keys.push_back(key);
  }
  Config config;
};

TEST_F(TypingTest, ConnectsTheKeyboardWithThePageTurnerOff) {
  config.enabled = 0;
  pass(Where::Typing);
  EXPECT_TRUE(radio().running);
  EXPECT_EQ(radio().armedAddr, KEYBOARD);
  EXPECT_GT(radio().polls, 0u);
}

TEST_F(TypingTest, StaysOffWithoutAKeyboard) {
  config.enabled = 1;
  config.keyboardAddr[0] = '\0';
  radio().bonds = {REMOTE};  // the page turner is no keyboard
  pass(Where::Typing);
  EXPECT_EQ(radio().creates, 0u);
}

TEST_F(TypingTest, PicksABondedKeyboardByItself) {
  config.keyboardAddr[0] = '\0';
  pass(Where::Typing);
  EXPECT_EQ(radio().armedAddr, KEYBOARD);
  link(KEYBOARD);
  EXPECT_TRUE(bleturner::keyboardLinked());
  link(REMOTE);
  EXPECT_FALSE(bleturner::keyboardLinked());
}

TEST_F(TypingTest, ADeviceWithAButtonTableIsNotPickedAsKeyboard) {
  config.keyboardAddr[0] = '\0';
  config.peerAddr[0] = '\0';
  ASSERT_NE(bleturner::editableTable(config.remotes, config.remoteCount, REMOTE, ""), nullptr);
  pass(Where::Typing);
  EXPECT_EQ(radio().armedAddr, KEYBOARD);
}

TEST_F(TypingTest, ADroppedKeyboardGetsItsReconnectBeforeTheNextCandidate) {
  config.keyboardAddr[0] = '\0';
  config.peerAddr[0] = '\0';
  pass(Where::Typing);
  link(KEYBOARD);
  pass(Where::Typing);
  radio().connected = false;
  const unsigned arms = radio().armCalls;
  pass(Where::Typing);
  EXPECT_EQ(radio().armCalls, arms);
  radio().now += 10000;
  pass(Where::Typing);
  EXPECT_EQ(radio().armCalls, arms + 1);
}

TEST_F(TypingTest, TriesEachCandidateInTurnAndThenGivesUp) {
  config.keyboardAddr[0] = '\0';
  config.peerAddr[0] = '\0';
  pass(Where::Typing);
  EXPECT_EQ(radio().armedAddr, REMOTE);
  radio().now += 10000;
  pass(Where::Typing);
  EXPECT_EQ(radio().armedAddr, KEYBOARD);
  for (int i = 0; i < 10; ++i) {
    radio().now += 10000;
    ++radio().advertisements;  // something is heard, so the idle stop does not end the turns first
    pass(Where::Typing);
  }
  EXPECT_EQ(radio().armCalls, 6u);
}

TEST_F(TypingTest, TheBookStillConnectsTheRemote) {
  config.enabled = 1;
  pass(Where::Typing, 1);
  ASSERT_TRUE(bleturner::beforeScreenChange());
  pass(Where::Reader, 2);
  EXPECT_TRUE(radio().running);
  EXPECT_EQ(radio().armedAddr, REMOTE);
}

TEST_F(TypingTest, KeysReachTheScreenOnlyFromTheKeyboard) {
  pass(Where::Typing);
  link(REMOTE);
  press('a', 0x04);
  bleturner::TypedKey key{};
  EXPECT_FALSE(bleturner::keyboardLinked());
  EXPECT_FALSE(bleturner::pollKey(key));
  link(KEYBOARD);
  press('b', 0x05);
  pass(Where::Typing);
  EXPECT_TRUE(bleturner::keyboardLinked());
  ASSERT_TRUE(bleturner::pollKey(key));
  EXPECT_EQ(key.ch, 'b');
  EXPECT_EQ(key.usage, 0x05);
  EXPECT_FALSE(bleturner::pollKey(key));
  EXPECT_TRUE(host().delivered.empty());
}

TEST_F(TypingTest, DoesNotPollALinkedKeyboard) {
  pass(Where::Typing);
  link(KEYBOARD);
  const unsigned polls = radio().polls;
  for (int i = 0; i < 5; ++i) pass(Where::Typing);
  EXPECT_EQ(radio().polls, polls) << "poll() would make held keys type twice";
  radio().connected = false;
  pass(Where::Typing);
  EXPECT_GT(radio().polls, polls) << "a dropped keyboard is looked for again";
}

TEST_F(TypingTest, GivesTheRadioToASyncAndTakesItBack) {
  pass(Where::Typing);
  link(KEYBOARD);
  EXPECT_TRUE(bleturner::stopNow(0));
  EXPECT_FALSE(radio().running);
  host().transfer = true;  // the sync holds the Bluetooth stack
  for (int i = 0; i < 3; ++i) pass(Where::Elsewhere);
  EXPECT_FALSE(radio().running);
  EXPECT_EQ(radio().creates, 1u);
  host().transfer = false;
  pass(Where::Typing);
  EXPECT_TRUE(radio().running);
  EXPECT_EQ(radio().armCalls, 2u);
}

TEST_F(TypingTest, StopsWhenNoKeyboardComesAndStartsAgainOnRequest) {
  pass(Where::Typing);
  ASSERT_TRUE(radio().running);
  radio().now += bleturner::kIdleOffMs;
  pass(Where::Typing);
  EXPECT_FALSE(radio().running);
  pass(Where::Typing);
  EXPECT_FALSE(radio().running);
  bleturner::requestConnect();
  pass(Where::Typing);
  EXPECT_TRUE(radio().running);
}

TEST_F(TypingTest, AHeapInPiecesNeverAsksForARestart) {
  host().heap = {bleturner::kStartFreeBytes, bleturner::kMinimumLargestBlockBytes - 1};
  for (int i = 0; i < 10; ++i) {
    pass(Where::Typing);
    radio().now += 6000;
  }
  EXPECT_FALSE(radio().running);
  EXPECT_FALSE(bleturner::detail::heapRestartWanted());
  EXPECT_TRUE(bleturner::status().readerDeferred);
}

TEST_F(TypingTest, PairingAKeyboardLeavesTheRemoteChosen) {
  config.enabled = 1;
  radio().queueStarts = false;
  config.keyboardAddr[0] = '\0';
  ASSERT_TRUE(bleturner::pair(KEYBOARD, "Keys", Role::Keyboard));
  link(KEYBOARD);
  EXPECT_TRUE(bleturner::service());
  EXPECT_STREQ(config.keyboardAddr, KEYBOARD);
  EXPECT_STREQ(config.keyboardName, "Keys");
  EXPECT_STREQ(config.peerAddr, REMOTE);

  // A bonded device is chosen as it is, and a pairing still waiting does not replace it.
  ASSERT_TRUE(bleturner::pair(KEYBOARD, "Keys", Role::Keyboard));
  bleturner::choose({"22:22:22:22:22:22", "K2"}, Role::Keyboard);
  EXPECT_FALSE(bleturner::service());
  EXPECT_STREQ(config.keyboardAddr, "22:22:22:22:22:22");
  EXPECT_STREQ(config.keyboardName, "K2");
  EXPECT_STREQ(config.peerAddr, REMOTE);
  bleturner::choose({KEYBOARD, "Keys"}, Role::Keyboard);
  EXPECT_STREQ(config.keyboardName, "Keys");

  // Picking the remote again while the keyboard is linked drops the keyboard first.
  radio().connects.clear();
  ASSERT_TRUE(bleturner::pair(REMOTE, "Remote", Role::PageTurner));
  EXPECT_TRUE(radio().connects.empty());
  EXPECT_FALSE(radio().connected);
  EXPECT_FALSE(bleturner::service());
  ASSERT_EQ(radio().connects.size(), 1u);
  EXPECT_EQ(radio().connects[0], REMOTE);
  link(REMOTE);
  EXPECT_TRUE(bleturner::service());
  EXPECT_STREQ(config.peerName, "Remote");

  EXPECT_TRUE(bleturner::forget(KEYBOARD));
  EXPECT_STREQ(config.keyboardAddr, "");
  EXPECT_STREQ(config.peerAddr, REMOTE);
}

}  // namespace
