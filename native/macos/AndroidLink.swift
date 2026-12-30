import Foundation

enum AndroidLink {
  static func matches(_ output: String, pad: String, mac: String, name: String) -> Bool {
    func address(_ s: String) -> String { s.uppercased().replacingOccurrences(of: "-", with: ":") }
    let lines = output.split(whereSeparator: \.isNewline).map(String.init)
    guard let first = lines.first, address(first) == address(pad), !name.isEmpty,
          [pad, mac].allSatisfy({ address($0).range(of: #"^([0-9A-F]{2}:){5}[0-9A-F]{2}$"#,
                                                   options: .regularExpression) != nil }) else { return false }
    // Android redacts the first four octets. Require one unambiguous record,
    // the local controller name, and an active authenticated Classic link.
    let ids = [address(mac), "XX:XX:XX:XX:" + address(mac).suffix(5)]
    let records = lines.filter {
      let parts = $0.split(separator: " ")
      return parts.count > 2 && parts[0] == "shim::record" && ids.contains(parts[2].uppercased())
    }
    guard records.count == 1, let row = records.first,
          row.contains(" SecureConn:T name:\"\(name)\" sec_prop:"),
          let fields = row.components(separatedBy: " sec_prop:").last,
          row.components(separatedBy: " sec_prop:").count == 2 else { return false }
    let flags = fields.split(separator: ",")
    guard flags.contains("bredr_authenticated:T"), flags.contains("bredr_encrypted:T"),
          flags.contains("bond_type:BOND_TYPE_PERSISTENT") else { return false }
    return lines.contains { line in
      ids.contains { line.trimmingCharacters(in: .whitespaces).uppercased().hasPrefix($0 + "(PUBLIC") }
        && line.contains("[ACL BR/EDR:Y ") && line.contains("Encryption status(BR/EDR): EncryptionStatus{keySize=16,")
        && line.hasSuffix(" " + name)
    }
  }

  static func check(adb: String, route: String? = nil, pad: String, mac: String, name: String) -> Bool {
    guard adb.hasPrefix("/") else { return false }
    let task = Process(), pipe = Pipe()
    task.executableURL = URL(fileURLWithPath: adb)
    // Without an explicit target adb refuses ambiguous device selections.
    var args = [String]()
    if let serial = route ?? ProcessInfo.processInfo.environment["PTRRELAY_SERIAL"], !serial.isEmpty {
      args = ["-s", serial]
    }
    task.arguments = args + ["shell", "settings get secure bluetooth_address && dumpsys bluetooth_manager | grep -E '^(shim::record| *[[:xdigit:]Xx:]+\\(Public)'"]
    task.standardOutput = pipe
    task.standardError = FileHandle.nullDevice
    task.standardInput = FileHandle.nullDevice
    do { try task.run() } catch { return false }
    DispatchQueue.global().asyncAfter(deadline: .now() + 3) {
      if task.isRunning { task.terminate() }
    }
    let data = pipe.fileHandleForReading.readDataToEndOfFile()
    task.waitUntilExit()
    return task.terminationStatus == 0 && matches(String(decoding: data, as: UTF8.self),
                                                   pad: pad, mac: mac, name: name)
  }
}
