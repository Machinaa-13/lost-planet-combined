// File-use log for the shell (job 08 track B, Hearth): which files the game actually uses, so the shell knows which
// folders a friend has to copy and which files the slim folder needs. Notes: notes\shell.md.
#pragma once
#include <cstdint>

void FileUseInstall();  // files.cpp FilesInstall(): reads [Dev] FileUseLog, loads files-used.csv, starts the flush thread
bool FileUseOn();       // cheap: is the log on?
// files.cpp CreateFileA/W hooks: every file the exe opens (ok = the open worked). write = opened for writing/creating.
void FileUseOpen(const char* path, bool write, bool ok);
// lp1_redirect.cpp getResource hook: a resource request (class name + path as the game asks for it), and the LP1 /
// lpc target when it was redirected (redirect = true).
void FileUseResource(const char* cls, const char* path, bool redirect);
