#include <SDCardManager.h>
#include <gtest/gtest.h>

#include "Notes.h"

using Names = std::vector<std::string>;

class InkDeckNotes : public testing::Test {
 protected:
  void SetUp() override {
    SdMan.tree.clear();
    SdMan.mkdir("/InkDeck");
    SdMan.mkdir("/InkDeck/Talks");
    SdMan.put("/InkDeck/b.md", "b");
    SdMan.put("/InkDeck/A.md", "a");
    SdMan.put("/InkDeck/photo.jpg", "");
    SdMan.put("/InkDeck/Talks/Intro.md", "intro");
  }
};

TEST_F(InkDeckNotes, ListsFoldersFirstThenNotes) {
  SdMan.mkdir("/InkDeck/.hidden");
  EXPECT_EQ(notes::list(""), (Names{"Talks/", "A.md", "b.md"}));
  EXPECT_EQ(notes::list("Talks"), (Names{"Intro.md"}));
  EXPECT_EQ(notes::list("gone"), Names{});
}

TEST_F(InkDeckNotes, AFullListStillShowsFolders) {
  for (size_t i = 0; i < notes::kMaxNotes + 5; ++i) SdMan.put("/InkDeck/a" + std::to_string(i) + ".md", "");
  SdMan.mkdir("/InkDeck/zz");
  const Names names = notes::list("");
  EXPECT_EQ(names.size(), notes::kMaxNotes + 2);
  EXPECT_EQ(names[1], "zz/");
  EXPECT_EQ(notes::baseName(names[1]), "zz");
  EXPECT_EQ(notes::baseName("Ideas.md"), "Ideas");
}

TEST_F(InkDeckNotes, ListRestoresAnInterruptedSaveInAFolder) {
  SdMan.put("/InkDeck/Talks/Lost.md.bak", "kept");
  EXPECT_EQ(notes::list("Talks"), (Names{"Intro.md", "Lost.md"}));
  EXPECT_EQ(SdMan.contentOf("/InkDeck/Talks/Lost.md"), "kept");
}

TEST_F(InkDeckNotes, NewNotesGoIntoTheOpenFolder) {
  SdMan.put("/InkDeck/Talks/Note 1.md", "");
  EXPECT_EQ(notes::newName(""), "Note 1.md");
  EXPECT_EQ(notes::newName("Talks"), "Talks/Note 2.md");
}

TEST_F(InkDeckNotes, RenamesAndMovesWithoutReplacing) {
  EXPECT_EQ(notes::renameNote("A.md", "B.md"), notes::Result::Exists);
  EXPECT_EQ(SdMan.contentOf("/InkDeck/b.md"), "b");
  EXPECT_EQ(notes::renameNote("A.md", "Talks/A.md"), notes::Result::Ok);
  EXPECT_EQ(SdMan.contentOf("/InkDeck/Talks/A.md"), "a");
  EXPECT_FALSE(SdMan.exists("/InkDeck/A.md"));
  EXPECT_EQ(notes::renameNote("gone.md", "new.md"), notes::Result::Failed);
}

TEST_F(InkDeckNotes, ChangesOnlyTheCaseOfAName) {
  EXPECT_EQ(notes::renameNote("b.md", "B.md"), notes::Result::Ok);
  EXPECT_EQ(notes::renameFolder("Talks", "TALKS"), notes::Result::Ok);
  EXPECT_EQ(notes::renameNote("A.md", "A.md"), notes::Result::Ok);
  EXPECT_EQ(notes::list(""), (Names{"TALKS/", "A.md", "B.md"}));
  EXPECT_EQ(notes::list("TALKS"), (Names{"Intro.md"}));
}

TEST_F(InkDeckNotes, LeftoverBackupsNeverReplaceAnotherNote) {
  // A save of c.md was cut off with only the backup left.
  SdMan.put("/InkDeck/c.md.bak", "c");
  EXPECT_EQ(notes::renameNote("A.md", "c.md"), notes::Result::Exists);
  EXPECT_EQ(SdMan.contentOf("/InkDeck/A.md"), "a");
  EXPECT_EQ(SdMan.contentOf("/InkDeck/c.md"), "c");
}

TEST_F(InkDeckNotes, DeletedNotesStayDeleted) {
  SdMan.put("/InkDeck/A.md.bak", "older");
  EXPECT_TRUE(notes::removeNote("A.md"));
  EXPECT_EQ(notes::list(""), (Names{"Talks/", "b.md"}));
  EXPECT_FALSE(notes::removeNote("A.md"));
}

TEST_F(InkDeckNotes, DeletesOnlyEmptyFolders) {
  SdMan.put("/InkDeck/Talks/Intro.md.tmp", "half a save");
  EXPECT_FALSE(notes::removeFolder("Talks"));
  EXPECT_EQ(SdMan.contentOf("/InkDeck/Talks/Intro.md"), "intro");
  EXPECT_TRUE(notes::removeNote("Talks/Intro.md"));
  EXPECT_TRUE(notes::removeFolder("Talks"));
  EXPECT_EQ(notes::createFolder("Talks"), notes::Result::Ok);
  EXPECT_EQ(notes::createFolder("talks"), notes::Result::Exists);
}
