import AppKit

// Run with ClipboardRelay.swift alone, using a private pasteboard and mock hub.
private var active: Int32 = -1
private var sent: [String] = []
func hub_sync_row() -> Int32 { active }
func hub_sync(_ row: Int32, _ on: Int32) -> Int32 {
  active = on == 1 ? row : -1
  return 1
}
func hub_copy(_ row: Int32, _ text: String) -> Int32 {
  precondition(row == active)
  sent.append(text)
  return 1
}

@main struct ClipboardTest {
  static func main() {
    let board = NSPasteboard.withUniqueName()
    defer { board.releaseGlobally() }
    let relay = ClipboardRelay(board)
    func put(_ value: String) {
      board.clearContents()
      board.setString(value, forType: .string)
    }
    put("before")
    precondition(relay.enable(0, true))
    relay.poll()
    precondition(sent.isEmpty)
    put("测试🙂")
    relay.poll()
    relay.poll()
    precondition(sent == ["测试🙂"])
    relay.receive(Data("返回🙂".utf8).base64EncodedString())
    precondition(board.string(forType: .string) == "返回🙂")
    relay.poll()
    relay.receive("AA==")
    precondition(board.string(forType: .string) == "返回🙂")
    put("private")
    board.setString("", forType: NSPasteboard.PasteboardType("org.nspasteboard.ConcealedType"))
    relay.poll()
    put(String(repeating: "a", count: 65537))
    relay.poll()
    precondition(relay.enable(0, false))
    put("offline")
    precondition(relay.enable(1, true))
    relay.poll()
    precondition(sent.count == 1)
    print("PASS: private pasteboard, UTF-8, no echo, limits, sensitive types and re-enable")
  }
}
