// NSXMLParser.m - the event-driven XML parser over libxml2's SAX2 interface
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause

// The whole document is parsed in -parse on the calling thread. With shouldProcessNamespaces the delegate gets
// local names and namespace URIs, otherwise qualified names, as Foundation reports them.

#import <Foundation/Foundation.h>
#include <libxml/parser.h>
#include <libxml/parserInternals.h>
#include <libxml/SAX2.h>

NSString *const NSXMLParserErrorDomain = @"NSXMLParserErrorDomain";

@interface NSXMLParser : NSObject {
    NSData *_data;
    NSInputStream *_stream;
    id _delegate;
    BOOL _processNamespaces, _reportPrefixes, _resolveExternal, _aborted;
    NSError *_error;
    xmlParserCtxtPtr _ctxt;
}
@property (assign) id delegate;
@property BOOL shouldProcessNamespaces;
@property BOOL shouldReportNamespacePrefixes;
@property BOOL shouldResolveExternalEntities;
@property (readonly, copy) NSError *parserError;
@end

static NSString *str(const xmlChar *s)
{
    return s ? [NSString stringWithUTF8String:(const char *)s] : nil;
}

static NSString *strn(const xmlChar *s, int len)
{
    return [[[NSString alloc] initWithBytes:s length:(NSUInteger)len encoding:NSUTF8StringEncoding] autorelease];
}

static NSString *qualified(const xmlChar *prefix, const xmlChar *local)
{
    return prefix ? [NSString stringWithFormat:@"%s:%s", (const char *)prefix, (const char *)local] : str(local);
}

#define PARSER ((NSXMLParser *)ctx)
#define DELEGATE_DOES(sel) ([PARSER->_delegate respondsToSelector:@selector(sel)])

@implementation NSXMLParser

@synthesize delegate = _delegate, shouldProcessNamespaces = _processNamespaces, shouldReportNamespacePrefixes = _reportPrefixes,
    shouldResolveExternalEntities = _resolveExternal;

static void startDocument(void *ctx)
{
    if (DELEGATE_DOES(parserDidStartDocument:))
        [PARSER->_delegate parserDidStartDocument:PARSER];
}

static void endDocument(void *ctx)
{
    if (DELEGATE_DOES(parserDidEndDocument:))
        [PARSER->_delegate parserDidEndDocument:PARSER];
}

static void startElement(void *ctx, const xmlChar *localname, const xmlChar *prefix, const xmlChar *URI, int nb_namespaces,
                         const xmlChar **namespaces, int nb_attributes, int nb_defaulted, const xmlChar **attributes)
{
    NSXMLParser *p = PARSER;
    if (p->_reportPrefixes && [p->_delegate respondsToSelector:@selector(parser:didStartMappingPrefix:toURI:)])
        for (int i = 0; i < nb_namespaces; i++)
            [p->_delegate parser:p didStartMappingPrefix:(str(namespaces[2 * i]) ?: @"") toURI:str(namespaces[2 * i + 1])];
    if (![p->_delegate respondsToSelector:@selector(parser:didStartElement:namespaceURI:qualifiedName:attributes:)])
        return;
    NSMutableDictionary *attrs = [NSMutableDictionary dictionary];
    for (int i = 0; i < nb_attributes; i++) {
        const xmlChar **a = attributes + 5 * i; // localname, prefix, URI, value, end
        NSString *name = p->_processNamespaces ? str(a[0]) : qualified(a[1], a[0]);
        attrs[name] = strn(a[3], (int)(a[4] - a[3]));
    }
    if (!p->_processNamespaces)
        for (int i = 0; i < nb_namespaces; i++) {
            NSString *key = namespaces[2 * i] ? [@"xmlns:" stringByAppendingString:str(namespaces[2 * i])] : @"xmlns";
            attrs[key] = str(namespaces[2 * i + 1]);
        }
    if (p->_processNamespaces)
        [p->_delegate parser:p didStartElement:str(localname) namespaceURI:(str(URI) ?: @"") qualifiedName:qualified(prefix, localname)
                  attributes:attrs];
    else
        [p->_delegate parser:p didStartElement:qualified(prefix, localname) namespaceURI:nil qualifiedName:nil attributes:attrs];
}

static void endElement(void *ctx, const xmlChar *localname, const xmlChar *prefix, const xmlChar *URI)
{
    NSXMLParser *p = PARSER;
    if ([p->_delegate respondsToSelector:@selector(parser:didEndElement:namespaceURI:qualifiedName:)]) {
        if (p->_processNamespaces)
            [p->_delegate parser:p didEndElement:str(localname) namespaceURI:(str(URI) ?: @"") qualifiedName:qualified(prefix, localname)];
        else
            [p->_delegate parser:p didEndElement:qualified(prefix, localname) namespaceURI:nil qualifiedName:nil];
    }
}

static void characters(void *ctx, const xmlChar *ch, int len)
{
    if (DELEGATE_DOES(parser:foundCharacters:))
        [PARSER->_delegate parser:PARSER foundCharacters:strn(ch, len)];
}

static void ignorableWhitespace(void *ctx, const xmlChar *ch, int len)
{
    if (DELEGATE_DOES(parser:foundIgnorableWhitespace:))
        [PARSER->_delegate parser:PARSER foundIgnorableWhitespace:strn(ch, len)];
}

static void cdataBlock(void *ctx, const xmlChar *value, int len)
{
    if (DELEGATE_DOES(parser:foundCDATA:))
        [PARSER->_delegate parser:PARSER foundCDATA:[NSData dataWithBytes:value length:(NSUInteger)len]];
    else
        characters(ctx, value, len);
}

static void comment(void *ctx, const xmlChar *value)
{
    if (DELEGATE_DOES(parser:foundComment:))
        [PARSER->_delegate parser:PARSER foundComment:str(value)];
}

static void processingInstruction(void *ctx, const xmlChar *target, const xmlChar *data)
{
    if (DELEGATE_DOES(parser:foundProcessingInstructionWithTarget:data:))
        [PARSER->_delegate parser:PARSER foundProcessingInstructionWithTarget:str(target) data:str(data)];
}

static void structuredError(void *ctx, const xmlError *error)
{
    NSXMLParser *p = PARSER;
    if (error == NULL || error->level < XML_ERR_ERROR || p->_error)
        return;
    NSString *message = error->message ? str((const xmlChar *)error->message) : @"XML parse error";
    p->_error = [[NSError errorWithDomain:NSXMLParserErrorDomain code:error->code
                                 userInfo:@{ NSLocalizedDescriptionKey : message }] retain];
}

- (instancetype)initWithData:(NSData *)data
{
    if ((self = [super init]))
        _data = [data copy];
    return self;
}

- (instancetype)initWithContentsOfURL:(NSURL *)url
{
    NSData *data = [NSData dataWithContentsOfURL:url];
    if (data == nil) {
        [self release];
        return nil;
    }
    return [self initWithData:data];
}

- (instancetype)initWithStream:(NSInputStream *)stream
{
    if ((self = [super init]))
        _stream = [stream retain];
    return self;
}

- (void)dealloc
{
    [_data release];
    [_stream release];
    [_error release];
    [super dealloc];
}

- (NSData *)_readStream
{
    NSMutableData *all = [NSMutableData data];
    uint8_t buf[16384];
    [_stream open];
    NSInteger n;
    while ((n = [_stream read:buf maxLength:sizeof(buf)]) > 0)
        [all appendBytes:buf length:(NSUInteger)n];
    [_stream close];
    return all;
}

- (BOOL)parse
{
    NSData *data = _data ? _data : [self _readStream];
    xmlSAXHandler sax;
    memset(&sax, 0, sizeof(sax));
    sax.initialized = XML_SAX2_MAGIC;
    sax.startDocument = startDocument;
    sax.endDocument = endDocument;
    sax.startElementNs = startElement;
    sax.endElementNs = endElement;
    sax.characters = characters;
    sax.ignorableWhitespace = ignorableWhitespace;
    sax.cdataBlock = cdataBlock;
    sax.comment = comment;
    sax.processingInstruction = processingInstruction;
    sax.serror = (xmlStructuredErrorFunc)structuredError;
    if (_resolveExternal) {
        sax.resolveEntity = xmlSAX2ResolveEntity;
        sax.getEntity = xmlSAX2GetEntity;
    }
    [self retain];
    _aborted = NO;
    [_error release];
    _error = nil;
    _ctxt = xmlCreatePushParserCtxt(&sax, self, NULL, 0, NULL);
    if (_ctxt == NULL) {
        [self release];
        return NO;
    }
    xmlCtxtUseOptions(_ctxt, XML_PARSE_NONET | (_resolveExternal ? XML_PARSE_NOENT : 0));
    xmlParseChunk(_ctxt, (const char *)[data bytes], (int)[data length], 1);
    xmlFreeParserCtxt(_ctxt);
    _ctxt = NULL;
    if (_aborted && _error == nil)
        _error = [[NSError errorWithDomain:NSXMLParserErrorDomain code:512 userInfo:nil] retain]; // NSXMLParserDelegateAbortedParseError
    if (_error && [_delegate respondsToSelector:@selector(parser:parseErrorOccurred:)])
        [_delegate parser:self parseErrorOccurred:_error];
    BOOL ok = _error == nil;
    [self release];
    return ok;
}

- (void)abortParsing
{
    _aborted = YES;
    if (_ctxt)
        xmlStopParser(_ctxt);
}

- (NSError *)parserError { return _error; }
- (NSInteger)lineNumber { return _ctxt ? xmlSAX2GetLineNumber(_ctxt) : 0; }
- (NSInteger)columnNumber { return _ctxt ? xmlSAX2GetColumnNumber(_ctxt) : 0; }
- (NSString *)publicID { return nil; }
- (NSString *)systemID { return nil; }

@end
