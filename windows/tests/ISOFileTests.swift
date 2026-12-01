import Foundation
struct SetupFailure: LocalizedError { let message: String; init(_ m:String){message=m};var errorDescription:String?{message} }
func expect(_ value:Bool)throws{if !value{throw SetupFailure("Assertion failed")}}
func rejects(_ operation:()throws->Void)throws{do{try operation()}catch{return};throw SetupFailure("Expected rejection")}
@main struct ISOFileTests {
 static func main() async throws {
  let dir=FileManager.default.temporaryDirectory.appendingPathComponent(UUID().uuidString)
  try FileManager.default.createDirectory(at:dir,withIntermediateDirectories:true);defer{try? FileManager.default.removeItem(at:dir)}
  let iso=dir.appendingPathComponent("Windows.iso");FileManager.default.createFile(atPath:iso.path,contents:nil)
  let file=try FileHandle(forWritingTo:iso);try file.truncate(atOffset:67108864);try file.seek(toOffset:32769);try file.write(contentsOf:Data("NSR03".utf8));try file.close()
  let(size,digest)=try ISOFileWork.hash(iso,validateISO:true);try expect(size==67108864 && validHash(digest))
  let part=dir.appendingPathComponent("part");let hash=try ISOFileWork.part(iso,offset:0,bytes:size,destination:part);try expect(hash==digest)
  let output=dir.appendingPathComponent("joined");FileManager.default.createFile(atPath:output.path,contents:nil)
  try ISOFileWork.append(part,to:output,bytes:size,checksum:digest);try expect(try ISOFileWork.hash(output).1==digest)
  try rejects{try ISOFileWork.append(part,to:output,bytes:size,checksum:String(repeating:"f",count:64))}
  let good=ISOManifest(version:1,kind:"iso",bytes:size,sha256:digest,parts:[ISOPart(name:"iso-00000.part",bytes:size,sha256:digest)]);try good.validate("iso")
  try rejects{try good.validate("disk")}
  try rejects{try ISOManifest(version:1,kind:"iso",bytes:size,sha256:digest,parts:[ISOPart(name:"../file",bytes:size,sha256:digest)]).validate("iso")}
  try rejects{try ISOManifest(version:1,kind:"iso",bytes:size+1,sha256:digest,parts:good.parts).validate("iso")}
  let fake=dir.appendingPathComponent("fake.iso");FileManager.default.createFile(atPath:fake.path,contents:nil)
  let fh=try FileHandle(forWritingTo:fake);try fh.truncate(atOffset:67108864);try fh.close();try rejects{_ = try ISOFileWork.hash(fake,validateISO:true)}
  let cancelled=Task{withUnsafeCurrentTask{$0?.cancel()};return try ISOFileWork.hash(iso)}
  do{_ = try await cancelled.value;throw SetupFailure("Cancellation ignored")}catch is CancellationError{}
  print("PASS actual ISO signature/hash/chunk/reassembly/manifest/cancellation checks; no real Windows conversion claimed")
 }
}
