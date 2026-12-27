/*
 * Copyright (c) 2026-present, the Ladybird developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

use crate::layout::node_data::NodeSlotId;

const ROWS_PER_PAGE: usize = 64;

type Page<T> = Box<[Option<(NodeSlotId, T)>; ROWS_PER_PAGE]>;

/// A value for some of the rows of the arena, in pages of rows made as a row in them gets its value: a memo of a few
/// rows costs their pages, wherever the rows are in the arena, and forgetting its values costs no more than they did.
pub(crate) struct RowMemo<T> {
    pages: Vec<Option<Page<T>>>,
    /// The index in `pages` of each page that holds values.
    pages_in_use: Vec<u32>,
    /// The pages that held the values forgotten last, for the next ones. A page the values after those had no use for
    /// is freed, so that a memo of many rows does not outlive the next one of a few.
    spare_pages: Vec<Page<T>>,
}

impl<T> Default for RowMemo<T> {
    fn default() -> Self {
        Self {
            pages: Vec::new(),
            pages_in_use: Vec::new(),
            spare_pages: Vec::new(),
        }
    }
}

impl<T: Copy> RowMemo<T> {
    pub(crate) fn get(&self, row: NodeSlotId) -> Option<T> {
        let index = row.slot_index() as usize;
        let page = self.pages.get(index / ROWS_PER_PAGE)?.as_deref()?;
        let (memoized_row, value) = page[index % ROWS_PER_PAGE]?;
        (memoized_row == row).then_some(value)
    }

    pub(crate) fn set(&mut self, row: NodeSlotId, value: T) {
        let index = row.slot_index() as usize;
        let page_index = index / ROWS_PER_PAGE;
        if self.pages.len() <= page_index {
            self.pages.resize_with(page_index + 1, || None);
        }
        let page = self.pages[page_index].get_or_insert_with(|| {
            self.pages_in_use.push(page_index as u32);
            match self.spare_pages.pop() {
                Some(mut page) => {
                    page.fill(None);
                    page
                }
                None => Box::new([None; ROWS_PER_PAGE]),
            }
        });
        page[index % ROWS_PER_PAGE] = Some((row, value));
    }

    pub(crate) fn clear(&mut self) {
        self.spare_pages.clear();
        for page_index in self.pages_in_use.drain(..) {
            self.spare_pages.extend(self.pages[page_index as usize].take());
        }
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn a_cleared_memo_holds_no_value_and_reuses_its_pages_once() {
        let row = |index| NodeSlotId::new(index, 1);
        let mut memo = RowMemo::default();
        for index in 0..1000 {
            memo.set(row(index), index);
        }
        assert_eq!(memo.get(row(999)), Some(999));
        assert_eq!(memo.get(NodeSlotId::new(999, 2)), None);
        let page_count = memo.pages_in_use.len();

        memo.clear();
        assert_eq!(memo.get(row(999)), None);
        assert_eq!(memo.spare_pages.len(), page_count);

        memo.set(row(5), 7);
        assert_eq!(memo.get(row(5)), Some(7));
        assert_eq!(memo.get(row(6)), None);
        assert_eq!(memo.spare_pages.len(), page_count - 1);

        memo.clear();
        assert_eq!(memo.spare_pages.len(), 1);
    }
}
