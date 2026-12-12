// Copyright (c) 2026 Nelaric Contributors
// Creates or edits a mod.io profile and publishes its actual UMF package as a platform release.
#include "ModioRequest.h"

#include "Async/Async.h"
#include "Containers/StringConv.h"
#include "HAL/FileManager.h"
#include "HttpModule.h"
#include "Interfaces/IHttpResponse.h"
#include "Misc/Paths.h"
#include "PlatformHttp.h"

namespace Mod::Distribution::Modio
{
namespace
{
constexpr int32 MaxLogoBytes = 8 * 1024 * 1024;

void AppendUtf8(TArray<uint8>& Bytes, const FString& Text)
{
	const FTCHARToUTF8 Encoded(*Text);
	Bytes.Append(reinterpret_cast<const uint8*>(Encoded.Get()), Encoded.Length());
}

/** @brief Keeps repeated mod.io form fields in order. Only constant field
 * and file names enter MIME headers.
 */
class FForm
{
public:
	void Add(const TCHAR* Name, const FString& Value)
	{
		Fields.Emplace(Name, Value);
	}

	void SetFields(const FHttpRequestRef& Http) const
	{
		TArray<FString> Parts;
		for (const TPair<FString, FString>& Field : Fields)
		{
			Parts.Add(FPlatformHttp::UrlEncode(Field.Key) + TEXT("=") + FPlatformHttp::UrlEncode(Field.Value));
		}
		Http->SetContentAsString(FString::Join(Parts, TEXT("&")));
	}

	// The returned prefix length lets progress exclude the form fields and MIME framing.
	int64 SetFile(const FHttpRequestRef& Http, const TCHAR* Key, const TCHAR* Filename, const TCHAR* Mime,
	              const TArray<uint8>& Bytes) const
	{
		const FString Boundary = TEXT("----UMF") + FGuid::NewGuid().ToString(EGuidFormats::Digits);
		const FString Start = TEXT("--") + Boundary + TEXT("\r\nContent-Disposition: form-data; name=\"");
		TArray<uint8> Body;
		Body.Reserve(Bytes.Num() + 4096);
		for (const TPair<FString, FString>& Field : Fields)
		{
			AppendUtf8(Body, Start + Field.Key + TEXT("\"\r\n\r\n") + Field.Value + TEXT("\r\n"));
		}
		AppendUtf8(Body, Start + Key + TEXT("\"; filename=\"") + Filename + TEXT("\"\r\nContent-Type: ") + Mime +
		                     TEXT("\r\n\r\n"));
		const int64 Prefix = Body.Num();
		Body.Append(Bytes);
		AppendUtf8(Body, TEXT("\r\n--") + Boundary + TEXT("--\r\n"));
		Http->SetHeader(TEXT("Content-Type"), TEXT("multipart/form-data; boundary=") + Boundary);
		Http->SetContent(MoveTemp(Body));
		return Prefix;
	}

private:
	TArray<TPair<FString, FString>> Fields;
};

FString VisibilityValue(const FString& Visibility)
{
	if (Visibility == TEXT("public") || Visibility == TEXT("1"))
	{
		return TEXT("1");
	}
	if (Visibility == TEXT("hidden") || Visibility == TEXT("private") || Visibility == TEXT("0"))
	{
		return TEXT("0");
	}
	return FString();
}

bool IsLogo(const TArray<uint8>& Logo, bool& bPng)
{
	constexpr uint8 Png[] = {137, 80, 78, 71, 13, 10, 26, 10};
	bPng = Logo.Num() >= 8 && FMemory::Memcmp(Logo.GetData(), Png, sizeof(Png)) == 0;
	return bPng || (Logo.Num() >= 3 && Logo[0] == 0xff && Logo[1] == 0xd8 && Logo[2] == 0xff);
}

void SetLogo(const FForm& Form, const FHttpRequestRef& Http, const TArray<uint8>& Logo, bool bPng)
{
	Form.SetFile(Http, TEXT("logo"), bPng ? TEXT("logo.png") : TEXT("logo.jpg"),
	             bPng ? TEXT("image/png") : TEXT("image/jpeg"), Logo);
}
} // namespace

void FOperation::Publish()
{
	const FModListing& Listing = Request.Listing;
	if (!Listing.Guid.IsValid() || Listing.Name.TrimStartAndEnd().IsEmpty() || Listing.Version.IsEmpty())
	{
		Fail(TEXT("InvalidPublication"), TEXT("A GUID, name and release version are required for publication."));
		return;
	}
	if (!Request.Visibility.IsEmpty() && VisibilityValue(Request.Visibility).IsEmpty())
	{
		Fail(TEXT("InvalidVisibility"), TEXT("Use Public or Hidden for mod.io visibility."));
		return;
	}
	for (const FString& Name : Listing.Platforms)
	{
		const FString Target = PlatformName(Name);
		if (Target.IsEmpty())
		{
			Fail(TEXT("UnsupportedPlatform"), TEXT("A release platform is unsupported by mod.io."));
			return;
		}
		Targets.AddUnique(Target);
	}
	if (Targets.IsEmpty())
	{
		Targets.Add(Platform);
	}
	Blob = MetadataBlob(Request, Targets);
	Source = MakeShared<FPackageUpload>();
	// Keep all file scanning off the game thread. The worker never reads session or callback state.
	AsyncTask(ENamedThreads::AnyBackgroundThreadNormalTask,
	          [Self = AsShared(), Package = Source, Path = Request.FilePath]()
	          {
		          const bool bReady = Package->Prepare(Path);
		          AsyncTask(ENamedThreads::GameThread,
		                    [Self, bReady]()
		                    {
			                    if (!Self->Complete)
			                    {
				                    return;
			                    }
			                    if (!bReady)
			                    {
				                    Self->Fail(TEXT("InvalidSource"),
				                               TEXT("Cannot read the package or it exceeds the mod.io size limit."));
				                    return;
			                    }
			                    Self->Resolve();
		                    });
	          });
}

void FOperation::PrepareProfile()
{
	const FString& Preview = Request.Listing.PreviewUrl;
	if (!Item.ItemId.IsEmpty() && (Preview.IsEmpty() || Preview.Equals(Item.PreviewUrl, ESearchCase::CaseSensitive)))
	{
		SaveProfile({});
		return;
	}
	if (Preview.StartsWith(TEXT("https://")))
	{
		// A preview is outside the API trust boundary and cannot receive the session or application key.
		const FHttpRequestRef Http = FHttpModule::Get().CreateRequest();
		Http->SetVerb(TEXT("GET"));
		Http->SetURL(Preview);
		const TSharedRef<TArray<uint8>> Buffer = MakeShared<TArray<uint8>>();
		const auto Receive = FHttpRequestStreamDelegateV2::CreateLambda(
		    [Buffer](void* Data, int64& Length)
		    {
			    if (Length < 0 || Length > MaxLogoBytes - Buffer->Num())
			    {
				    Length = 0;
				    return;
			    }
			    Buffer->Append(static_cast<const uint8*>(Data), static_cast<int32>(Length));
		    });
		if (!Http->SetResponseBodyReceiveStreamDelegateV2(Receive))
		{
			Fail(TEXT("StreamingUnavailable"), TEXT("The HTTP backend cannot receive the mod.io preview."));
			return;
		}
		Send(Http, [this, Buffer](const IHttpResponse&) { SaveProfile(MoveTemp(*Buffer)); });
		return;
	}

	FString Path = Preview;
	if (Path.IsEmpty() && !LogoPath.IsEmpty())
	{
		Path = FPaths::ConvertRelativePathToFull(FPaths::ProjectDir(), LogoPath);
	}
	if (Path.IsEmpty() || FPaths::IsRelative(Path))
	{
		Fail(TEXT("LogoRequired"), TEXT("Supply a PNG or JPEG preview or configure LogoPath to create a mod.io item."));
		return;
	}
	TUniquePtr<FArchive> File(IFileManager::Get().CreateFileReader(*Path));
	if (!File || File->TotalSize() <= 0 || File->TotalSize() > MaxLogoBytes)
	{
		Fail(TEXT("InvalidLogo"), TEXT("Cannot open the preview or it exceeds 8 MiB."));
		return;
	}
	TArray<uint8> Logo;
	Logo.SetNumUninitialized(static_cast<int32>(File->TotalSize()));
	File->Serialize(Logo.GetData(), Logo.Num());
	if (File->IsError())
	{
		Fail(TEXT("InvalidLogo"), TEXT("Cannot read the preview image."));
		return;
	}
	SaveProfile(MoveTemp(Logo));
}

void FOperation::SaveProfile(TArray<uint8> Logo)
{
	const bool bCreate = Item.ItemId.IsEmpty();
	bool bPng = false;
	if ((bCreate || !Logo.IsEmpty()) && !IsLogo(Logo, bPng))
	{
		Fail(TEXT("InvalidLogo"), TEXT("mod.io requires a PNG or JPEG logo of at least 512 by 288 pixels."));
		return;
	}

	// Editing a logo is a separate media endpoint, whereas creation requires an inline logo.
	if (!bCreate && !Logo.IsEmpty())
	{
		const FHttpRequestRef Media = Api(TEXT("POST"), ModsPath / Item.ItemId / TEXT("media"));
		SetLogo(FForm(), Media, Logo, bPng);
		SendApi(Media, [this](const FJsonObject&) { SaveProfile({}); });
		return;
	}

	const FModListing& Listing = Request.Listing;
	FForm Form;
	Form.Add(TEXT("name"), Listing.Name);
	Form.Add(TEXT("summary"), (Listing.Description.IsEmpty() ? Listing.Name : Listing.Description).Left(250));
	Form.Add(TEXT("description"), Listing.Description);
	Form.Add(TEXT("metadata_blob"), Blob);
	if (!Request.Visibility.IsEmpty())
	{
		Form.Add(TEXT("visible"), VisibilityValue(Request.Visibility));
	}
	for (const FString& Pair : MetadataPairs(Listing.Guid, Request.GameVersion, Listing.Categories))
	{
		Form.Add(TEXT("metadata_kvp[]"), Pair);
	}
	for (const FString& Tag : Listing.Tags)
	{
		Form.Add(TEXT("tags[]"), Tag);
	}

	const FHttpRequestRef Http = Api(TEXT("POST"), bCreate ? ModsPath : ModsPath / Item.ItemId);
	if (bCreate)
	{
		SetLogo(Form, Http, Logo, bPng);
	}
	else
	{
		Form.SetFields(Http);
	}
	SendApi(Http,
	        [this](const FJsonObject& Profile)
	        {
		        FModListing Saved;
		        if (!ReadMod(Profile, GameId, Provider, Platform, Saved) || Saved.Guid != Request.Listing.Guid ||
		            (!Item.ItemId.IsEmpty() && Saved.ItemId != Item.ItemId))
		        {
			        Fail(TEXT("InvalidResponse"), TEXT("The saved mod.io profile did not match the publication."));
			        return;
		        }
		        Item = MoveTemp(Saved);
		        PublishedId = Item.ItemId;
		        StartUpload();
	        });
}

void FOperation::StartUpload()
{
	if (Source->Size() <= PartBytes)
	{
		ReadPart();
		return;
	}
	const FHttpRequestRef Http = Api(TEXT("POST"), ModsPath / PublishedId / TEXT("files/multipart"));
	Http->SetContentAsString(TEXT("filename=package.zip"));
	SendApi(Http,
	        [this](const FJsonObject& Session)
	        {
		        const FString Id = String(Session, TEXT("upload_id"));
		        FGuid SessionId;
		        if (!FGuid::ParseExact(Id, EGuidFormats::DigitsWithHyphens, SessionId) || !SessionId.IsValid())
		        {
			        Fail(TEXT("InvalidResponse"), TEXT("mod.io did not return a multipart upload ID."));
			        return;
		        }
		        UploadId = Id;
		        ReadPart();
	        });
}

void FOperation::ReadPart()
{
	AsyncTask(ENamedThreads::AnyBackgroundThreadNormalTask,
	          [Self = AsShared(), Package = Source, Offset = Uploaded]()
	          {
		          TArray<uint8> Bytes;
		          const bool bRead = Package->ReadPart(Offset, Bytes);
		          AsyncTask(ENamedThreads::GameThread,
		                    [Self, bRead, Bytes = MoveTemp(Bytes)]() mutable
		                    {
			                    if (!Self->Complete)
			                    {
				                    return;
			                    }
			                    if (!bRead)
			                    {
				                    Self->Fail(TEXT("ReadFailed"), TEXT("Could not read the next package part."));
				                    return;
			                    }
			                    if (Self->UploadId.IsEmpty())
			                    {
				                    Self->AddFile(MoveTemp(Bytes));
			                    }
			                    else
			                    {
				                    Self->PutPart(MoveTemp(Bytes));
			                    }
		                    });
	          });
}

void FOperation::PutPart(TArray<uint8> Bytes)
{
	const FString Path = ModsPath / PublishedId / TEXT("files/multipart?upload_id=") + UploadId;
	const FHttpRequestRef Http = Api(TEXT("PUT"), Path);
	const int32 Count = Bytes.Num();
	Http->SetHeader(TEXT("Content-Range"),
	                FString::Printf(TEXT("bytes %lld-%lld/%lld"), Uploaded, Uploaded + Count - 1, Source->Size()));
	// This endpoint expects the raw byte range, without a MIME envelope.
	Http->SetContent(MoveTemp(Bytes));
	Track(Http, Uploaded, Source->Size());
	SendApi(Http,
	        [this, Count](const FJsonObject& Part)
	        {
		        if (String(Part, TEXT("upload_id")) != UploadId || Number(Part, TEXT("part_size")) != Count ||
		            Number(Part, TEXT("part_number")) != Uploaded / PartBytes + 1)
		        {
			        Fail(TEXT("InvalidResponse"), TEXT("mod.io acknowledged an unexpected upload part."));
			        return;
		        }
		        Uploaded += Count;
		        if (Uploaded == Source->Size())
		        {
			        CompleteUpload();
		        }
		        else
		        {
			        ReadPart();
		        }
	        });
}

void FOperation::CompleteUpload()
{
	const FString Path = ModsPath / PublishedId / TEXT("files/multipart/complete?upload_id=") + UploadId;
	SendApi(Api(TEXT("POST"), Path),
	        [this](const FJsonObject& Session)
	        {
		        const int64 Status = Number(Session, TEXT("status"), -1);
		        if (String(Session, TEXT("upload_id")) != UploadId || Status < 0 || Status > 3)
		        {
			        Fail(TEXT("UploadFailed"), TEXT("mod.io could not complete the upload session."));
			        return;
		        }
		        if (Status == 3)
		        {
			        AddFile({});
			        return;
		        }
		        WaitForUpload();
	        });
}

void FOperation::WaitForUpload()
{
	if (--PollsLeft < 0)
	{
		Fail(TEXT("UploadTimeout"), TEXT("Timed out waiting for mod.io to process the upload."));
		return;
	}
	Timer = FTSTicker::GetCoreTicker().AddTicker(
	    TEXT("ModioUploadProcessing"), 3.0f,
	    [Self = AsShared()](float)
	    {
		    Self->Timer.Reset();
		    const FString Path =
		        Self->ModsPath / Self->PublishedId / TEXT("files/multipart/sessions?status=3&_limit=100");
		    Self->SendApi(Self->Api(TEXT("GET"), Path),
		                  [Self](const FJsonObject& Reply)
		                  {
			                  TArray<FObject> Sessions;
			                  int32 Total = 0;
			                  if (!ReadPage(Reply, Sessions, Total))
			                  {
				                  Self->Fail(TEXT("InvalidResponse"), TEXT("Invalid mod.io upload session list."));
				                  return;
			                  }
			                  for (const FObject& Session : Sessions)
			                  {
				                  if (String(*Session, TEXT("upload_id")) == Self->UploadId &&
				                      Number(*Session, TEXT("status")) == 3)
				                  {
					                  Self->AddFile({});
					                  return;
				                  }
			                  }
			                  Self->WaitForUpload();
		                  });
		    return false;
	    });
}

void FOperation::AddFile(TArray<uint8> Bytes)
{
	const FHttpRequestRef Http = Api(TEXT("POST"), ModsPath / PublishedId / TEXT("files"));
	FForm Form;
	Form.Add(TEXT("version"), Request.Listing.Version);
	Form.Add(TEXT("changelog"), Request.Listing.Changelog);
	Form.Add(TEXT("metadata_blob"), Blob);
	Form.Add(TEXT("active"), TEXT("true"));
	for (const FString& Target : Targets)
	{
		Form.Add(TEXT("platforms[]"), Target);
	}
	if (UploadId.IsEmpty())
	{
		const int64 Prefix = Form.SetFile(Http, TEXT("filedata"), TEXT("package.zip"), TEXT("application/zip"), Bytes);
		Track(Http, 0, Source->Size(), Prefix);
	}
	else
	{
		Form.Add(TEXT("upload_id"), UploadId);
		Form.SetFields(Http);
	}

	SendApi(Http,
	        [this](const FJsonObject& File)
	        {
		        // Newly accepted files can still be pending platform approval. Preserve the returned release.
		        if (!ReadRelease(File, FString(), Item) ||
		            !Item.Version.Equals(Request.Listing.Version, ESearchCase::CaseSensitive))
		        {
			        Fail(TEXT("InvalidResponse"), TEXT("mod.io returned an unexpected release after upload."));
			        return;
		        }
		        Succeed();
	        });
}
} // namespace Mod::Distribution::Modio
