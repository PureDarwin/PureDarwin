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
// apps call the accessors by the selectors of Swift's open source overlay
extension NSDictionary {
  @objc public subscript(key: Any) -> Any? {
    @objc(__swift_objectForKeyedSubscript:)
    get { return self.object(forKey: key as AnyObject) }
  }

  @objc(__swiftInitWithDictionary_NSDictionary:)
  public convenience init(dictionary otherDictionary: __shared NSDictionary) {
    let keys = otherDictionary.allKeys
    self.init(objects: keys.map { otherDictionary.object(forKey: $0 as AnyObject)! as AnyObject }, forKeys: keys.map { $0 as AnyObject })
  }
}

extension NSMutableDictionary {
  @objc override public subscript(key: Any) -> Any? {
    @objc(__swift_objectForKeyedSubscript:)
    get { return self.object(forKey: key as AnyObject) }
    @objc(__swift_setObject:forKeyedSubscript:)
    set {
      let copyingKey = _unsafeReferenceCast(key as AnyObject, to: NSCopying.self)
      if let newValue { self.setObject(newValue, forKey: copyingKey) } else { self.removeObject(forKey: copyingKey) }
    }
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
