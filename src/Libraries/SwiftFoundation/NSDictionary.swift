// NSDictionary literal support for PD's Foundation headers
@_exported import Foundation

extension NSDictionary : ExpressibleByDictionaryLiteral {
  public required convenience init(dictionaryLiteral elements: (Any, Any)...) {
    let keys = elements.map { $0.0 as AnyObject }
    let values = elements.map { $0.1 as AnyObject }
    self.init(objects: values as [AnyObject], forKeys: keys as [AnyObject])
  }
}

// the header takes id<NSCopying> keys, Swift keys are any bridged value
extension NSDictionary {
  public subscript(key: Any) -> Any? {
    return self.object(forKey: key as AnyObject)
  }
}


extension NSDictionary: Sequence {
  final public class Iterator: IteratorProtocol {
    let dictionary: NSDictionary
    let keys: NSEnumerator
    init(_ d: NSDictionary) { dictionary = d; keys = d.keyEnumerator }
    public func next() -> (key: Any, value: Any)? {
      guard let k = keys.nextObject else { return nil }
      return (key: k, value: dictionary.object(forKey: k)!)
    }
  }

  public func makeIterator() -> Iterator { Iterator(self) }
}
