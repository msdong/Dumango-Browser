/*
 * Copyright (c) 2026-present, the Dumango Browser developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

// The limit for files whose passwords or bookmarks are taken over, as in SettingsUI.cpp. A file counts before it is
// read, since reading a larger one could use up the memory of the page.
const maximumImportFileSize = 64 * 1024 * 1024;

export const importFileIsTooLarge = file => file.size > maximumImportFileSize;
export const importFileTooLargeMessage = "Die Datei ist größer als 64 MiB und wird nicht übernommen.";
