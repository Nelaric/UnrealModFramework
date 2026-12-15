// Copyright (c) 2026 Nelaric Contributors
// Keeps the actual system selection alive across the picker-to-worker handoff.
#include "ModAppleFileSource.h"

#include "Platform/ModFileCopy.h"

#include "Containers/Map.h"
#include "HAL/CriticalSection.h"
#include "Misc/Guid.h"
#include "Misc/ScopeLock.h"
#include "Templates/UniquePtr.h"

#import <Foundation/Foundation.h>

namespace Mod::IO
{
namespace
{
bool IsLocalFile(NSURL* URL)
{
    return [URL isFileURL] && (!URL.host.length || [URL.host caseInsensitiveCompare:@"localhost"] == NSOrderedSame) &&
           !URL.user && !URL.password && !URL.port && [URL.path isAbsolutePath] && ![URL.path hasPrefix:@"//"];
}

// A picker can grant access on the NSURL object itself. Recreating it from absoluteString loses that grant.
struct FScopedDocument
{
    explicit FScopedDocument(NSURL* FileURL) : URL(FileURL), bAccessing([FileURL startAccessingSecurityScopedResource])
    {
#if !__has_feature(objc_arc)
        [URL retain];
#endif
    }

    FScopedDocument(const FScopedDocument&) = delete;
    FScopedDocument& operator=(const FScopedDocument&) = delete;

    ~FScopedDocument()
    {
        if (bAccessing)
        {
            [URL stopAccessingSecurityScopedResource];
        }
#if !__has_feature(objc_arc)
        [URL release];
#endif
    }

    NSURL* URL;
    bool bAccessing;
};

// Each selection owns its own scope even if two pickers return the same filename. Transfer ownership
// under the lock, then perform all coordination, I/O, callbacks and scope release outside it.
FCriticalSection SelectionLock;
TMap<FString, TUniquePtr<FScopedDocument>> Selections;

TUniquePtr<FScopedDocument> TakeSelection(const FString& Source)
{
    TUniquePtr<FScopedDocument> Document;
    FScopeLock Lock(&SelectionLock);
    Selections.RemoveAndCopyValue(Source, Document);
    return Document;
}

bool CopyCoordinated(Private::FModFileCopy& Copy, NSURL* URL)
{
    NSFileCoordinator* Coordinator = [[NSFileCoordinator alloc] initWithFilePresenter:nil];
    NSError* CoordinationError = nil;
    __block bool bCopied = false;
    // File providers can materialize a different local URL. Its bytes are valid inside the accessor.
    [Coordinator coordinateReadingItemAtURL:URL
                                   options:NSFileCoordinatorReadingWithoutChanges
                                     error:&CoordinationError
                                byAccessor:^(NSURL* LocalURL) {
                                    if (IsLocalFile(LocalURL))
                                    {
                                        bCopied = Copy.CopyPhysicalFile(FString(LocalURL.path));
                                    }
                                }];
#if !__has_feature(objc_arc)
    [Coordinator release];
#endif
    if (CoordinationError || (!bCopied && Copy.Error.IsEmpty()))
    {
        Copy.Error = TEXT("Could not access the selected Apple document. Check its availability and read permission.");
        return false;
    }
    return bCopied;
}
} // namespace

FString RetainPickedModSource(CFURLRef Reference)
{
    NSURL* FileURL = (__bridge NSURL*)Reference;
    @autoreleasepool
    {
        if (!IsLocalFile(FileURL))
        {
            return {};
        }

        auto Document = MakeUnique<FScopedDocument>(FileURL);
        const FString Source =
            FString(Private::FModFileCopy::PickerPrefix) + FGuid::NewGuid().ToString(EGuidFormats::Digits);
        FScopeLock Lock(&SelectionLock);
        Selections.Add(Source, MoveTemp(Document));
        return Source;
    }
}

void ReleasePickedModSource(const FString& Source)
{
    @autoreleasepool
    {
        TakeSelection(Source).Reset();
    }
}

bool Private::FModFileCopy::CopyAppleFile(const FString& Source, const FString& Path)
{
    @autoreleasepool
    {
        if (Path.IsEmpty())
        {
            const TUniquePtr<FScopedDocument> Document = TakeSelection(Source);
            if (!Document)
            {
                Error = TEXT("The selected Apple document reference is invalid or has already been consumed.");
                return false;
            }
            return CopyCoordinated(*this, Document->URL);
        }

        // In-container files and non-sandboxed games can read ordinary paths without acquiring a scope.
        FScopedDocument Document([NSURL fileURLWithPath:Path.GetNSString() isDirectory:NO]);
        return Document.bAccessing ? CopyCoordinated(*this, Document.URL) : CopyPhysicalFile(Path);
    }
}
} // namespace Mod::IO
