#pragma once
#include <functional>

#include "FS.h"
#include "WiFiClient.h"

#define HTTP_CODE_OK 200
#define HTTP_CODE_PARTIAL_CONTENT 206

namespace fake {
struct Reply {
  int code = 404;
  std::string body;
  int contentLength = -2;              // -2 = the true length; -1 = not sent
};
struct Request { std::string url, userAgent, user, password; bool tls; size_t from = 0; };
inline std::function<Reply(const std::string &url)> web;   // unset = every request fails
inline std::vector<Request> requests;
inline size_t cutAfter = 0;            // the connection breaks after so many bytes. 0: it does not
inline bool ranges = true;             // the server can continue from the middle
}  // namespace fake

class HTTPClient {
 public:
  bool begin(WiFiClient &c, const char *url) {
    c_ = &c;
    rq_ = {url, "", "", "", c.secure(), 0};
    return !strncmp(url, "http", 4);
  }
  void setUserAgent(const char *ua) { rq_.userAgent = ua; }
  void setAuthorization(const char *u, const char *p) { rq_.user = u; rq_.password = p; }
  void addHeader(const char *k, const char *v) { if (!strcmp(k, "Range")) rq_.from = strtoul(v + 6, nullptr, 10); }
  void setTimeout(uint32_t) {}
  int GET() {
    fake::requests.push_back(rq_);
    // The wrong kind of client for the scheme cannot complete a handshake.
    if (!fake::web || rq_.tls != (rq_.url.compare(0, 8, "https://") == 0)) return -1;
    if (!c_->handshake()) return -1;
    rp_ = fake::web(rq_.url);
    if (rq_.from && fake::ranges && rp_.code == 200) { rp_.code = 206; rp_.body.erase(0, rq_.from); }
    if (fake::cutAfter && rp_.body.size() > fake::cutAfter) { rp_.contentLength = (int)rp_.body.size(); rp_.body.resize(fake::cutAfter); }
    c_->body = rp_.body;
    c_->pos = 0;
    return rp_.code;
  }
  int getSize() const { return rp_.contentLength == -2 ? (int)rp_.body.size() : rp_.contentLength; }
  String getString() const { return String(rp_.body); }
  WiFiClient *getStreamPtr() { return c_; }
  bool connected() const { return c_ && c_->available() > 0; }
  // The real one mallocs 4 KB, which the board does not have while TLS is open.
  int writeToStream(Stream *s) { return rq_.tls ? -8 : (int)s->write((const uint8_t *)rp_.body.data(), rp_.body.size()); }
  void end() {}

 private:
  WiFiClient *c_ = nullptr;
  fake::Request rq_;
  fake::Reply rp_;
};
