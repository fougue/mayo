/****************************************************************************
** Copyright (c) 2016, Fougue SAS <https://www.fougue.pro>
** SPDX-License-Identifier: BSD-2-Clause
****************************************************************************/

#include "application.h"
#include "filepath_conv.h"
#include "property_builtins.h"
#include "string_conv.h"
#include "task_common.h"

#include <BinXCAFDrivers_DocumentRetrievalDriver.hxx>
#include <BinXCAFDrivers_DocumentStorageDriver.hxx>
#include <XmlXCAFDrivers_DocumentRetrievalDriver.hxx>
#include <XmlXCAFDrivers_DocumentStorageDriver.hxx>
#if OCC_VERSION_HEX < 0x070500
#  include <CDF_Session.hxx>
#endif

#include <atomic>
#include <stdexcept>
#include <unordered_map>

namespace Mayo {

class Document::FormatBinaryRetrievalDriver : public BinXCAFDrivers_DocumentRetrievalDriver {
public:
    explicit FormatBinaryRetrievalDriver(const ApplicationPtr& app)
        : m_app(app)
    {}

#if OCC_VERSION_HEX < 0x070600
    OccHandle<CDM_Document> CreateDocument() override {
        return m_app->newDocument(Document::Format::Binary);
    }
#endif

private:
    ApplicationPtr m_app;
};

class Document::FormatXmlRetrievalDriver : public XmlXCAFDrivers_DocumentRetrievalDriver {
public:
    explicit FormatXmlRetrievalDriver(const ApplicationPtr& app)
        : m_app(app)
    {}

#if OCC_VERSION_HEX < 0x070600
    OccHandle<CDM_Document> CreateDocument() override {
        return m_app->newDocument(Document::Format::Xml);
    }
#endif

private:
    ApplicationPtr m_app;
};

// Pimpl of Application class
struct Application::Private {
    // Sequence to generate unique integers
    // Used to create an identifier for each Document object (unique in the scope of an Application)
    // TODO Introduce a Sequence class with currentValue() and nextValue() member functions
    std::atomic<Document::Identifier> m_seqDocumentIdentifier = {};

    // Mapping of identifier -> Document
    std::unordered_map<Document::Identifier, DocumentPtr> m_mapIdentifierDocument;

    // Storage for Application::autoExpandCompoundToAssembly()
    bool m_autoExpandCompoundToAssembly = true;
};

struct ApplicationI18N {
    MAYO_DECLARE_TEXT_ID_FUNCTIONS(Mayo::Application)
};

Application::Application()
    : d(new Private)
{
}

Application::~Application()
{
    delete d;
}

int Application::documentCount() const
{
#if OCC_VERSION_HEX >= 0x070500
    return this->NbDocuments();
#else
    int count = 0;
    for (DocumentIterator it(this); it.hasNext(); it.next())
        ++count;

    return count;
#endif
}

DocumentPtr Application::newDocument(Document::Format docFormat)
{
    const char* docNameFormat = Document::toNameFormat(docFormat);
#if OCC_VERSION_HEX >= 0x070600
    OccHandle<CDM_Document> stdDoc;
#else
    OccHandle<TDocStd_Document> stdDoc;
#endif
    this->NewDocument(docNameFormat, stdDoc);
    return DocumentPtr::DownCast(stdDoc);
}

DocumentPtr Application::openDocument(const FilePath& filepath, PCDM_ReaderStatus* ptrReadStatus)
{
    OccHandle<TDocStd_Document> stdDoc;
    const PCDM_ReaderStatus readStatus = this->Open(filepathTo<TCollection_ExtendedString>(filepath), stdDoc);
    if (ptrReadStatus)
        *ptrReadStatus = readStatus;

    DocumentPtr doc = DocumentPtr::DownCast(stdDoc);
    // NOTE Application::addDocument() is called by Application::NewDocument()
    if (doc)
        doc->setFilePath(filepath);

    return doc;
}

DocumentPtr Application::findDocumentByIndex(int docIndex) const
{
    OccHandle<TDocStd_Document> doc;
#if OCC_VERSION_HEX >= 0x080000
    doc = XCAFApp_Application::GetDocument(docIndex + 1);
#else
    XCAFApp_Application::GetDocument(docIndex + 1, doc);
#endif
    return !doc.IsNull() ? DocumentPtr::DownCast(doc) : DocumentPtr{};
}

DocumentPtr Application::findDocumentByIdentifier(Document::Identifier docIdent) const
{
    auto itFound = d->m_mapIdentifierDocument.find(docIdent);
    return itFound != d->m_mapIdentifierDocument.cend() ? itFound->second : DocumentPtr{};
}

DocumentPtr Application::findDocumentByLocation(const FilePath& location) const
{
    for (const auto& [docId, docPtr] : d->m_mapIdentifierDocument) {
        if (filepathEquivalent(docPtr->filePath(), location))
            return docPtr;
    }

    return {};
}

int Application::findIndexOfDocument(const DocumentPtr& doc) const
{
    if (doc.IsNull() || !doc->IsOpened() || doc->Application().get() != this)
        return -1;

    for (DocumentIterator it(this); it.hasNext(); it.next()) {
        if (it.current() == doc)
            return it.currentIndex();
    }

    return -1;
}

void Application::closeDocument(const DocumentPtr& doc)
{
    if (this->findIndexOfDocument(doc) < 0)
        return;

    XCAFApp_Application::Close(doc);
    doc->signalNameChanged.disconnectAll();
    doc->signalFilePathChanged.disconnectAll();
    doc->signalEntityAdded.disconnectAll();
    doc->signalEntityAboutToBeDestroyed.disconnectAll();
    this->signalDocumentClosed.send(doc);
    //doc->Main().ForgetAllAttributes(true/*clearChildren*/);
}

bool Application::autoExpandCompoundToAssembly() const
{
    return d->m_autoExpandCompoundToAssembly;
}

void Application::setAutoExpandCompoundToAssembly(bool on)
{
    d->m_autoExpandCompoundToAssembly = on;
}

void Application::defineMayoFormat(const ApplicationPtr& app)
{
    if (!app)
        return;

    constexpr auto strFougueCopyright = "Copyright (c) 2016, Fougue SAS <https://www.fougue.pro>";
    app->DefineFormat(
        Document::NameFormatBinary,
        to_OccAsciiString(ApplicationI18N::textIdTr("Binary Mayo Document Format")),
        "myb",
        makeOccHandle<Document::FormatBinaryRetrievalDriver>(app),
        makeOccHandle<BinXCAFDrivers_DocumentStorageDriver>()
    );
    app->DefineFormat(
        Document::NameFormatXml,
        to_OccAsciiString(ApplicationI18N::textIdTr("XML Mayo Document Format")),
        "myx",
        makeOccHandle<Document::FormatXmlRetrievalDriver>(app),
        makeOccHandle<XmlXCAFDrivers_DocumentStorageDriver>(strFougueCopyright)
    );
}

gsl::span<const char*> Application::envOpenCascadeOptions()
{
    static const char* arrayOptionName[] = {
        "MMGT_OPT",
        "MMGT_CLEAR",
        "MMGT_REENTRANT",
        "CSF_LANGUAGE",
        "CSF_EXCEPTION_PROMPT"
    };
    return arrayOptionName;
}

gsl::span<const char*> Application::envOpenCascadePaths()
{
    static const char* arrayPathName[] = {
        "CSF_SHMessage",
        "CSF_MDTVTexturesDirectory",
        "CSF_ShadersDirectory",
        "CSF_XSMessage",
        "CSF_TObjMessage",
        "CSF_StandardDefaults",
        "CSF_PluginDefaults",
        "CSF_XCAFDefaults",
        "CSF_TObjDefaults",
        "CSF_StandardLiteDefaults",
        "CSF_IGESDefaults",
        "CSF_STEPDefaults",
        "CSF_XmlOcafResource",
        "CSF_MIGRATION_TYPES"
    };
    return arrayPathName;
}
#if OCC_VERSION_HEX >= 0x070600
void Application::NewDocument(const TCollection_ExtendedString& format, OccHandle<CDM_Document>& outDocument)
#else
void Application::NewDocument(const TCollection_ExtendedString& format, OccHandle<TDocStd_Document>& outDocument)
#endif
{
    // Extended from XCAFApp_Application::NewDocument() implementation, ensure that in future
    // OpenCascade versions this code is still compatible!
    DocumentPtr newDoc;
    const std::string strFormat = to_stdString(format);
    if (strFormat == Document::NameFormatBinary)
        newDoc = new Document(this, Document::Format::Binary);
    else if (strFormat == Document::NameFormatXml)
        newDoc = new Document(this, Document::Format::Xml);

    if (!newDoc)
        throw std::runtime_error("Application::NewDocument() unknown format '" + strFormat + "'");

    CDF_Application::Open(newDoc); // Add the document in the session
    this->addDocument(newDoc);
    outDocument = newDoc;
}

#if OCC_VERSION_HEX >= 0x070600
void Application::InitDocument(const OccHandle<CDM_Document>& doc) const
#else
void Application::InitDocument(const OccHandle<TDocStd_Document>& doc) const
#endif
{
    XCAFApp_Application::InitDocument(doc);
}

void Application::notifyDocumentAboutToClose(Document::Identifier docIdent)
{
    auto itFound = d->m_mapIdentifierDocument.find(docIdent);
    if (itFound != d->m_mapIdentifierDocument.end()) {
        this->signalDocumentAboutToClose.send(itFound->second);
        d->m_mapIdentifierDocument.erase(itFound);
    }
}

void Application::addDocument(const DocumentPtr& doc)
{
    if (!doc.IsNull()) {
        doc->setIdentifier(d->m_seqDocumentIdentifier.fetch_add(1));
        d->m_mapIdentifierDocument.insert({ doc->identifier(), doc });
        this->InitDocument(doc);
        doc->initXCaf();

        doc->signalNameChanged.connectSlot([=](const std::string& name) {
            this->signalDocumentNameChanged.send(doc, name);
        });
        doc->signalFilePathChanged.connectSlot([=](const FilePath& fp) {
            this->signalDocumentFilePathChanged.send(doc, fp);
        });
        doc->signalEntityAdded.connectSlot([=](TreeNodeId entityId) {
            this->signalDocumentEntityAdded.send(doc, entityId);
        });
        doc->signalEntityAboutToBeDestroyed.connectSlot([=](TreeNodeId entityId) {
            this->signalDocumentEntityAboutToBeDestroyed.send(doc, entityId);
        });
        this->signalDocumentAdded.send(doc);
    }
}

Application::DocumentIterator::DocumentIterator(const ApplicationPtr& app)
    : DocumentIterator(app.get())
{
}

Application::DocumentIterator::DocumentIterator([[maybe_unused]] const Application* app)
#if OCC_VERSION_HEX >= 0x070500
    : CDF_DirectoryIterator(app->myDirectory)
#else
    : CDF_DirectoryIterator(CDF_Session::CurrentSession()->Directory())
#endif
    , m_app(app)
{
    if (this->skipForeignDocuments())
        m_currentIndex = 0;
}

bool Application::DocumentIterator::skipForeignDocuments()
{
#if OCC_VERSION_HEX >= 0x070500
    return this->MoreDocument();
#else
    while (this->MoreDocument()) {
        const DocumentPtr doc = this->current();
        if (!doc.IsNull() && doc->IsOpened() && doc->Application().get() == m_app)
            return true;

        this->NextDocument();
    }

    return false;
#endif
}

bool Application::DocumentIterator::hasNext() const
{
    return const_cast<DocumentIterator*>(this)->MoreDocument();
}

void Application::DocumentIterator::next()
{
    this->NextDocument();
    if (this->skipForeignDocuments())
        ++m_currentIndex;
    else
        m_currentIndex = -1;
}

DocumentPtr Application::DocumentIterator::current() const
{
    return DocumentPtr::DownCast(const_cast<DocumentIterator*>(this)->Document());
}

} // namespace Mayo
