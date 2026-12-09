/*
 * pd_cdsa_reqparser.cpp - the requirement language parser, called directly
 *
 * Apple's reqparser.cpp reaches the ANTLR parser through a csparser.bundle plug-in found in the Security
 * framework's PlugIns directory. Here the parser is part of the framework, so the same entry points call
 * findAntlrPlugin() of antlrplugin.cpp without loading a bundle.
 *
 * Derived from reqparser.cpp of Security-55471.14.18, Copyright (c) 2006-2011 Apple Inc. All Rights Reserved,
 * under the Apple Public Source License 2.0 (see apple-55471/APPLE_LICENSE).
 */
#include "reqparser.h"
#include "antlrplugin.h"
#include "cserror.h"
#include <CoreFoundation/CoreFoundation.h>

namespace Security {
namespace CodeSigning {

template <class Result, class Source>
static const Result *parse(Source source, const Result *(*AntlrPlugin::*func)(Source, std::string &))
{
	std::string errors;
	if (const Result *result = (findAntlrPlugin()->*func)(source, errors))
		return result;
	else
		CSError::throwMe(errSecCSReqInvalid, kSecCFErrorRequirementSyntax, CFTempString(errors));
}

template <>
const Requirement *RequirementParser<Requirement>::operator () (std::FILE *source)
{
	return parse(source, &AntlrPlugin::fileRequirement);
}

template <>
const Requirement *RequirementParser<Requirement>::operator () (const std::string &source)
{
	return parse(source, &AntlrPlugin::stringRequirement);
}

template <>
const Requirements *RequirementParser<Requirements>::operator () (std::FILE *source)
{
	return parse(source, &AntlrPlugin::fileRequirements);
}

template <>
const Requirements *RequirementParser<Requirements>::operator () (const std::string &source)
{
	return parse(source, &AntlrPlugin::stringRequirements);
}

template <>
const BlobCore *RequirementParser<BlobCore>::operator () (std::FILE *source)
{
	return parse(source, &AntlrPlugin::fileGeneric);
}

template <>
const BlobCore *RequirementParser<BlobCore>::operator () (const std::string &source)
{
	return parse(source, &AntlrPlugin::stringGeneric);
}

}	// CodeSigning
}	// Security
