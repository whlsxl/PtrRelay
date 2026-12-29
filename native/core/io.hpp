#pragma once
#include "protocol.hpp"
#include <memory>
#include <uv.h>
namespace uch {
using std::string;
inline uv_loop_t loop;
inline uint64_t now() { return uv_now(&loop); }
inline void allocate(uv_handle_t *, size_t n, uv_buf_t *b) {
  *b = uv_buf_init(new char[n], unsigned(n));
}
struct TCP {
  uv_tcp_t socket{};
  uv_connect_t request{};
  bool closing = false;
  std::function<void()> lost;
  std::function<void(const string &)> receive;
  TCP() {
    uv_tcp_init(&loop, &socket);
    socket.data = this;
    uv_tcp_nodelay(&socket, 1);
  }
  void close() {
    if (closing)
      return;
    closing = true;
    uv_close((uv_handle_t *)&socket,
             [](uv_handle_t *h) { delete static_cast<TCP *>(h->data); });
    if (lost)
      lost();
  }
  void read() {
    // Apply after accept/connect as well, once the OS socket exists.
    uv_tcp_nodelay(&socket, 1);
    int rc = uv_read_start((uv_stream_t *)&socket, allocate,
                           [](uv_stream_t *s, ssize_t n, const uv_buf_t *b) {
                             auto self = static_cast<TCP *>(s->data);
                             std::unique_ptr<char[]> owned(b->base);
                             if (n < 0)
                               self->close();
                             else if (n && self->receive)
                               self->receive(string(b->base, n));
                           });
    if (rc < 0)
      close();
  }
  void connect(const string &host, int port) {
    sockaddr_in addr{};
    request.data = this;
    if (uv_ip4_addr(host.c_str(), port, &addr) < 0 ||
        uv_tcp_connect(&request, &socket, (sockaddr *)&addr,
                       [](uv_connect_t *r, int status) {
                         auto self = static_cast<TCP *>(r->data);
                         if (status < 0)
                           self->close();
                         else if (!self->closing)
                           self->read();
                       }) < 0)
      close();
  }
  void send(string payload) {
    if (closing)
      return;
    struct Write {
      uv_write_t request{};
      string data;
    };
    auto w = new Write{};
    w->data = std::move(payload);
    w->request.data = w;
    uv_buf_t b = uv_buf_init(w->data.data(), unsigned(w->data.size()));
    if (socket.write_queue_size > 1048576 ||
        uv_write(&w->request, (uv_stream_t *)&socket, &b, 1,
                 [](uv_write_t *r, int status) {
                   auto self = static_cast<TCP *>(r->handle->data);
                   delete static_cast<Write *>(r->data);
                   if (status < 0)
                     self->close();
                 }) < 0) {
      delete w;
      close();
    }
  }
};
// Collect stdout and process exit independently. Both must finish before next
// ADB step.
struct Child {
  uv_process_t process{};
  uv_pipe_t output{};
  string result;
  bool ended = false, eof = false, reaped = false;
  int status = -1;
  uv_timer_t *stopTimer = nullptr;
  std::function<void(int, string)> done;
  void finish() {
    if (!ended || !eof)
      return;
    uv_close((uv_handle_t *)&output,
             [](uv_handle_t *h) { delete static_cast<Child *>(h->data); });
    done(status, result);
  }
  static Child *start(std::vector<string> args,
                      std::function<void(int, string)> cb) {
    auto p = new Child;
    p->done = std::move(cb);
    uv_pipe_init(&loop, &p->output, 0);
    p->output.data = p;
    p->process.data = p;
    std::vector<char *> argv;
    for (auto &arg : args)
      argv.push_back(arg.data());
    argv.push_back(nullptr);
    uv_stdio_container_t streams[3]{};
    streams[1].flags = uv_stdio_flags(UV_CREATE_PIPE | UV_WRITABLE_PIPE);
    streams[1].data.stream = (uv_stream_t *)&p->output;
    uv_process_options_t options{};
    options.file = argv[0];
    options.args = argv.data();
    options.stdio_count = 3;
    options.stdio = streams;
    options.flags = UV_PROCESS_WINDOWS_HIDE;
    options.exit_cb = [](uv_process_t *proc, int64_t code, int sig) {
      auto p = static_cast<Child *>(proc->data);
      p->ended = true;
      if (p->stopTimer) {
        uv_close((uv_handle_t *)p->stopTimer, [](uv_handle_t *handle) {
          delete reinterpret_cast<uv_timer_t *>(handle);
        });
        p->stopTimer = nullptr;
      }
      p->status = sig ? -1 : int(code);
      uv_close((uv_handle_t *)proc, [](uv_handle_t *h) {
        auto p = static_cast<Child *>(h->data);
        p->reaped = true;
        p->finish();
      });
    };
    int rc = uv_spawn(&loop, &p->process, &options);
    if (rc < 0) {
      uv_close((uv_handle_t *)&p->process, nullptr);
      p->result = uv_strerror(rc);
      p->ended = p->eof = true;
      p->finish();
      return nullptr;
    }
    uv_read_start(streams[1].data.stream, allocate,
                  [](uv_stream_t *s, ssize_t n, const uv_buf_t *b) {
                    auto p = static_cast<Child *>(s->data);
                    std::unique_ptr<char[]> owned(b->base);
                    if (n > 0 && p->result.size() < 65536)
                      p->result.append(b->base, n);
                    if (n < 0) {
                      p->eof = true;
                      if (p->reaped)
                        p->finish();
                    }
                  });
    return p;
  }
  void stop() {
    if (ended || stopTimer)
      return;
    uv_process_kill(&process, SIGTERM);
#ifndef _WIN32
    // A server stuck during shutdown must not block subsequent layout changes.
    stopTimer = new uv_timer_t{};
    uv_timer_init(&loop, stopTimer);
    stopTimer->data = this;
    uv_timer_start(
        stopTimer,
        [](uv_timer_t *timer) {
          auto child = static_cast<Child *>(timer->data);
          if (!child->ended)
            uv_process_kill(&child->process, SIGKILL);
        },
        600, 0);
#endif
  }
};
} // namespace uch
