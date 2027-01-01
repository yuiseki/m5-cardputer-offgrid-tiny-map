// An in-memory card behind Arduino's fs::File.
//
// Behaviour copied from the ESP32 core (libraries/FS/src/vfs_api.cpp on top of
// FatFs), because the firmware's cache logic is written against it:
//
//   - open("w") truncates at once and fails when the parent directory is missing
//   - rename() **fails when the destination exists**; it does not replace
//   - mkdir() of an existing directory succeeds, of a missing parent fails
//   - a read-mode handle cannot write and a write-mode handle cannot read
//   - copies of a File share one position, like the real shared_ptr handle
//
// Files can also be backed by a function instead of bytes, so a test can hold a
// 77 GiB split archive without allocating one.
#pragma once
#define FS_H

#include <functional>
#include <map>
#include <memory>

#include "Arduino.h"

#define FILE_READ "r"
#define FILE_WRITE "w"
#define FILE_APPEND "a"

namespace fake {
struct Node {
  bool dir = false;
  std::string data;
  uint64_t virtSize = 0;                          // used when gen is set
  std::function<uint8_t(uint64_t)> gen;
  uint64_t size() const { return gen ? virtSize : data.size(); }
};

struct Card {
  bool inserted = true;
  bool mounted = false;
  std::map<std::string, std::shared_ptr<Node>> nodes;
  // Fault injection
  long long spaceLeft = -1;                       // bytes until "disk full"; -1 = unlimited
  long long failAfter = -1;                       // one write fails after so many bytes, the next ones do not
  int losesTail = 0;                              // so many close() lose what was still in the buffer, and do not say so
  bool renameFails = false;
  std::string readOnlyPath;                       // opening this path for write fails
  // Counters
  long seeks = 0, reads = 0;

  void reset() { *this = Card(); }
  static std::string parent(const std::string &p) {
    const size_t s = p.rfind('/');
    return s == 0 || s == std::string::npos ? "/" : p.substr(0, s);
  }
  bool has(const std::string &p) const { return nodes.count(p) != 0; }
  bool isDir(const std::string &p) const {
    if (p == "/") return true;
    auto it = nodes.find(p);
    return it != nodes.end() && it->second->dir;
  }
  // Test-side setup: creates parents as needed.
  void put(const std::string &p, const std::string &bytes) {
    for (std::string d = parent(p); d != "/"; d = parent(d)) mkdirRaw(d);
    auto n = std::make_shared<Node>();
    n->data = bytes;
    nodes[p] = n;
  }
  void putVirtual(const std::string &p, uint64_t size, std::function<uint8_t(uint64_t)> gen) {
    put(p, "");
    nodes[p]->gen = std::move(gen);
    nodes[p]->virtSize = size;
  }
  void mkdirRaw(const std::string &d) {
    auto n = std::make_shared<Node>();
    n->dir = true;
    nodes[d] = n;
  }
  std::string get(const std::string &p) const {
    auto it = nodes.find(p);
    return it == nodes.end() ? std::string() : it->second->data;
  }
};
inline Card card;
}  // namespace fake

namespace fs {

struct FileImpl {
  std::string path, base;
  std::shared_ptr<fake::Node> node;
  uint64_t pos = 0;
  bool canWrite = false, append = false;
  std::vector<std::string> children;              // directories only
  size_t next = 0;
};

class File : public Stream {
 public:
  File() {}
  explicit File(std::shared_ptr<FileImpl> p) : p_(std::move(p)) {}
  operator bool() const { return p_ && p_->node; }
  void close() {
    if (*this && p_->canWrite && fake::card.losesTail > 0 && p_->pos > 100) { fake::card.losesTail--; p_->node->data.resize((size_t)p_->pos - 100); }
    if (p_) p_->node.reset();
  }
  size_t size() const { return *this ? (size_t)p_->node->size() : 0; }
  size_t position() const { return *this ? (size_t)p_->pos : 0; }
  bool isDirectory() const { return *this && p_->node->dir; }
  const char *path() const { return p_ ? p_->path.c_str() : ""; }
  const char *name() const { return p_ ? p_->base.c_str() : ""; }

  using Print::write;
  size_t write(const uint8_t *b, size_t n) override {
    if (!*this || !p_->canWrite || p_->node->dir) return 0;
    if (fake::card.failAfter >= 0 && (fake::card.failAfter -= (long long)n) < 0) return 0;
    if (fake::card.spaceLeft >= 0) {
      n = (size_t)std::min<long long>((long long)n, fake::card.spaceLeft);
      fake::card.spaceLeft -= (long long)n;
    }
    std::string &d = p_->node->data;
    if (p_->append) p_->pos = d.size();
    if (d.size() < p_->pos + n) d.resize((size_t)p_->pos + n);
    memcpy(&d[0] + p_->pos, b, n);
    p_->pos += n;
    return n;
  }
  int available() override { return readable() ? (int)(p_->node->size() - p_->pos) : 0; }
  int read() override { uint8_t b; return read(&b, 1) == 1 ? b : -1; }
  size_t read(uint8_t *b, size_t n) {
    if (!readable()) return 0;
    fake::card.reads++;
    const uint64_t left = p_->node->size() - p_->pos;
    if (n > left) n = (size_t)left;
    if (p_->node->gen) for (size_t i = 0; i < n; i++) b[i] = p_->node->gen(p_->pos + i);
    else memcpy(b, p_->node->data.data() + p_->pos, n);
    p_->pos += n;
    return n;
  }
  bool seek(uint32_t pos) {                       // 32-bit on purpose, as on the device
    if (!*this || pos > p_->node->size()) return false;
    fake::card.seeks++;
    p_->pos = pos;
    return true;
  }
  File openNextFile();

 private:
  bool readable() const { return *this && !p_->canWrite && !p_->node->dir && p_->pos <= p_->node->size(); }
  std::shared_ptr<FileImpl> p_;
};

class FS {
 public:
  File open(const char *path, const char *mode = FILE_READ) {
    fake::Card &c = fake::card;
    if (!c.mounted || !path || path[0] != '/') return File();
    const std::string p(path);
    auto f = std::make_shared<FileImpl>();
    f->path = p;
    f->base = p.substr(p.rfind('/') + 1);
    if (mode[0] == 'r') {
      if (p != "/" && !c.has(p)) return File();
      if (c.isDir(p)) {
        f->node = std::make_shared<fake::Node>();
        f->node->dir = true;
        for (auto &kv : c.nodes)
          if (fake::Card::parent(kv.first) == p) f->children.push_back(kv.first);
      } else {
        f->node = c.nodes[p];
        f->canWrite = mode[1] == '+';
      }
      return File(f);
    }
    if (c.isDir(p) || !c.isDir(fake::Card::parent(p)) || p == c.readOnlyPath) return File();
    f->canWrite = true;
    f->append = mode[0] == 'a';
    if (!c.has(p)) c.nodes[p] = std::make_shared<fake::Node>();
    f->node = c.nodes[p];
    if (!f->append) { f->node->data.clear(); f->node->gen = nullptr; }
    return File(f);
  }
  File open(const String &p, const char *mode = FILE_READ) { return open(p.c_str(), mode); }
  bool exists(const char *p) { return fake::card.mounted && (fake::card.has(p) || !strcmp(p, "/")); }
  bool remove(const char *p) {
    if (!fake::card.mounted || !fake::card.has(p) || fake::card.isDir(p)) return false;
    return fake::card.nodes.erase(p) == 1;
  }
  bool rename(const char *a, const char *b) {
    fake::Card &c = fake::card;
    if (!c.mounted || c.renameFails || !c.has(a) || c.has(b) || !c.isDir(fake::Card::parent(b))) return false;
    c.nodes[b] = c.nodes[a];
    c.nodes.erase(a);
    return true;
  }
  bool mkdir(const char *p) {
    fake::Card &c = fake::card;
    if (!c.mounted) return false;
    if (c.has(p)) return c.isDir(p);
    if (!c.isDir(fake::Card::parent(p))) return false;
    c.mkdirRaw(p);
    return true;
  }
  bool rmdir(const char *p) {
    fake::Card &c = fake::card;
    if (!c.mounted || !c.isDir(p)) return false;
    for (auto &kv : c.nodes) if (fake::Card::parent(kv.first) == p) return false;
    return c.nodes.erase(p) == 1;
  }
};

inline File File::openNextFile() {
  while (p_ && p_->next < p_->children.size()) {
    File f = FS().open(p_->children[p_->next++].c_str());
    if (f) return f;
  }
  return File();
}

}  // namespace fs
using fs::File;
