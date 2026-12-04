#include <gtest/gtest.h>

#include <thread>
#include <vector>

#include "winnow/mailbox.hpp"

using winnow::LatestMailbox;

TEST(Mailbox, LatestWinsAndCountsDrops) {
  LatestMailbox<int> box;
  EXPECT_FALSE(box.put(1));
  EXPECT_TRUE(box.put(2));   // 1 was never taken: dropped
  EXPECT_TRUE(box.put(3));
  EXPECT_EQ(box.take(), 3);
  EXPECT_FALSE(box.put(4));  // slot was empty again
  const auto c = box.counts();
  EXPECT_EQ(c.put, 4u);
  EXPECT_EQ(c.dropped, 2u);
  EXPECT_EQ(c.taken, 1u);
}

TEST(Mailbox, CloseReleasesWaitingConsumerAndKeepsPendingItem) {
  LatestMailbox<int> box;
  box.put(7);
  box.close();
  EXPECT_EQ(box.take(), 7);
  EXPECT_EQ(box.take(), std::nullopt);
}

TEST(Mailbox, BlockedConsumerWakesOnClose) {
  LatestMailbox<int> box;
  std::optional<int> got = 1;
  std::thread consumer([&] { got = box.take(); });
  box.close();
  consumer.join();
  EXPECT_EQ(got, std::nullopt);
}

TEST(Mailbox, ConcurrentProducerConsumerAccountsForEveryItem) {
  LatestMailbox<int> box;
  constexpr int kItems = 20000;
  std::vector<int> seen;
  std::thread consumer([&] {
    while (auto v = box.take()) seen.push_back(*v);
  });
  for (int i = 0; i < kItems; ++i) box.put(i);
  box.close();
  consumer.join();
  const auto c = box.counts();
  EXPECT_EQ(c.put, static_cast<uint64_t>(kItems));
  EXPECT_EQ(c.taken + c.dropped, c.put);           // nothing lost unaccounted, nothing queued
  EXPECT_EQ(seen.size(), c.taken);
  EXPECT_EQ(seen.back(), kItems - 1);              // the last item always survives
  for (size_t i = 1; i < seen.size(); ++i) EXPECT_LT(seen[i - 1], seen[i]);  // never out of order
}

TEST(Mailbox, PutWaitNeverDropsAndDeliversInOrder) {
  LatestMailbox<int> box;
  constexpr int kItems = 5000;
  std::vector<int> seen;
  std::thread consumer([&] {
    while (auto v = box.take()) seen.push_back(*v);
  });
  for (int i = 0; i < kItems; ++i) box.put_wait(i);
  box.close();
  consumer.join();
  const auto c = box.counts();
  EXPECT_EQ(c.dropped, 0u);
  ASSERT_EQ(seen.size(), static_cast<size_t>(kItems));
  for (int i = 0; i < kItems; ++i) EXPECT_EQ(seen[static_cast<size_t>(i)], i);
}

TEST(Mailbox, PutWaitReturnsOnceClosed) {
  LatestMailbox<int> box;
  box.put(1);                              // slot full, nobody taking
  std::thread producer([&] { box.put_wait(2); });
  box.close();                             // must release the blocked producer
  producer.join();
  EXPECT_EQ(box.take(), 1);
  EXPECT_EQ(box.take(), std::nullopt);
}

TEST(DropOldestQueue, KeepsTheNewestWhenFullAndCountsDiscards) {
  winnow::DropOldestQueue<int> q(2);
  EXPECT_FALSE(q.push(1));
  EXPECT_FALSE(q.push(2));
  EXPECT_TRUE(q.push(3));   // 1 discarded
  EXPECT_EQ(q.dropped(), 1u);
  EXPECT_EQ(q.pop(), 2);
  EXPECT_EQ(q.pop(), 3);
  q.close();
  EXPECT_EQ(q.pop(), std::nullopt);
}

TEST(DropOldestQueue, ConcurrentItemsArriveInOrderAndAreAllAccountedFor) {
  winnow::DropOldestQueue<int> q(2);
  constexpr int kItems = 20000;
  std::vector<int> seen;
  std::thread consumer([&] {
    while (auto v = q.pop()) seen.push_back(*v);
  });
  for (int i = 0; i < kItems; ++i) q.push(i);
  q.close();
  consumer.join();
  EXPECT_EQ(seen.size() + q.dropped(), static_cast<size_t>(kItems));
  EXPECT_EQ(seen.back(), kItems - 1);
  for (size_t i = 1; i < seen.size(); ++i) EXPECT_LT(seen[i - 1], seen[i]);
}
