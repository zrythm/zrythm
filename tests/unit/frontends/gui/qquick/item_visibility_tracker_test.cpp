// SPDX-FileCopyrightText: © 2026 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense

#include <memory>

#include "frontends/gui/qquick/item_visibility_tracker.h"

#include <QQuickItem>
#include <QQuickWindow>
#include <QSignalSpy>
#include <QTest>

#include "helpers/scoped_qguiapplication.h"

#include <gtest/gtest.h>

namespace zrythm::frontends::gui::qquick
{

class ItemVisibilityTrackerTest : public ::testing::Test
{
protected:
  // Shows @p window and waits until it is exposed
  static void show_window (QQuickWindow &window)
  {
    window.resize (200, 200);
    window.show ();
    ASSERT_TRUE (QTest::qWaitFor ([&window] () {
      return window.isExposed ();
    }));
  }

  test_helpers::ScopedQGuiApplication app_;
};

TEST_F (ItemVisibilityTrackerTest, ItemOutsideWindowIsNotActive)
{
  QQuickItem            item;
  ItemVisibilityTracker tracker;
  tracker.setItem (&item);

  EXPECT_FALSE (tracker.active ());
}

// The item counts as active while it and its ancestors are visible and the
// window is exposed.
TEST_F (ItemVisibilityTrackerTest, ActiveFollowsItemAndAncestorVisibility)
{
  QQuickWindow window;
  QQuickItem   parent;
  parent.setWidth (100);
  parent.setHeight (100);
  QQuickItem child;
  child.setWidth (50);
  child.setHeight (50);
  child.setParentItem (&parent);
  parent.setParentItem (window.contentItem ());
  ItemVisibilityTracker tracker;
  tracker.setItem (&child);
  QSignalSpy spy (&tracker, &ItemVisibilityTracker::activeChanged);

  EXPECT_FALSE (tracker.active ());

  show_window (window);
  ASSERT_TRUE (QTest::qWaitFor ([&tracker] () { return tracker.active (); }));
  EXPECT_EQ (spy.size (), 1);

  parent.setVisible (false);
  EXPECT_FALSE (tracker.active ());
  parent.setVisible (true);
  EXPECT_TRUE (tracker.active ());
  EXPECT_EQ (spy.size (), 3);

  child.setVisible (false);
  EXPECT_FALSE (tracker.active ());
  child.setVisible (true);
  EXPECT_TRUE (tracker.active ());
  EXPECT_EQ (spy.size (), 5);
}

// An item with zero width or height is not active.
TEST_F (ItemVisibilityTrackerTest, ZeroSizeItemIsNotActive)
{
  QQuickWindow window;
  QQuickItem   item;
  item.setParentItem (window.contentItem ());
  ItemVisibilityTracker tracker;
  tracker.setItem (&item);

  show_window (window);
  EXPECT_FALSE (tracker.active ());

  item.setWidth (50);
  item.setHeight (50);
  EXPECT_TRUE (tracker.active ());

  item.setHeight (0);
  EXPECT_FALSE (tracker.active ());
}

// An item outside the window is not active.
TEST_F (ItemVisibilityTrackerTest, OffWindowItemIsNotActive)
{
  QQuickWindow window;
  QQuickItem   item;
  item.setWidth (50);
  item.setHeight (50);
  item.setX (300);
  item.setParentItem (window.contentItem ());
  ItemVisibilityTracker tracker;
  tracker.setItem (&item);

  show_window (window);
  EXPECT_FALSE (tracker.active ());

  item.setX (10);
  EXPECT_TRUE (tracker.active ());
}

// An item clipped outside the viewport of a clipping ancestor is not
// active. Moving the content into the viewport makes it active again.
TEST_F (ItemVisibilityTrackerTest, ClippedItemFollowsClipRect)
{
  QQuickWindow window;
  QQuickItem   viewport;
  viewport.setWidth (100);
  viewport.setHeight (100);
  viewport.setClip (true);
  viewport.setParentItem (window.contentItem ());
  QQuickItem content;
  content.setWidth (100);
  content.setHeight (300);
  content.setParentItem (&viewport);
  QQuickItem item;
  item.setWidth (50);
  item.setHeight (50);
  item.setY (150);
  item.setParentItem (&content);
  ItemVisibilityTracker tracker;
  tracker.setItem (&item);

  show_window (window);
  EXPECT_FALSE (tracker.active ());

  content.setY (-100);
  EXPECT_TRUE (tracker.active ());

  content.setY (0);
  EXPECT_FALSE (tracker.active ());

  viewport.setClip (false);
  EXPECT_TRUE (tracker.active ());
}

TEST_F (ItemVisibilityTrackerTest, HiddenWindowDeactivatesItem)
{
  QQuickWindow window;
  QQuickItem   item;
  item.setWidth (50);
  item.setHeight (50);
  item.setParentItem (window.contentItem ());
  ItemVisibilityTracker tracker;
  tracker.setItem (&item);

  show_window (window);
  ASSERT_TRUE (QTest::qWaitFor ([&tracker] () { return tracker.active (); }));

  window.hide ();
  EXPECT_TRUE (QTest::qWaitFor ([&tracker] () { return !tracker.active (); }));
}

TEST_F (ItemVisibilityTrackerTest, DeletingItemDeactivatesTracker)
{
  QQuickWindow window;
  auto         item = std::make_unique<QQuickItem> ();
  item->setWidth (50);
  item->setHeight (50);
  item->setParentItem (window.contentItem ());
  ItemVisibilityTracker tracker;
  tracker.setItem (item.get ());

  show_window (window);
  ASSERT_TRUE (QTest::qWaitFor ([&tracker] () { return tracker.active (); }));

  item.reset ();
  EXPECT_FALSE (tracker.active ());
  EXPECT_EQ (tracker.item (), nullptr);
}
}
