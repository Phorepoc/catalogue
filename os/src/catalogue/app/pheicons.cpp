// Copyright The Phorepoc Authors
// SPDX-License-Identifier: AGPL-3.0-only

// pheicons.cpp -- OURS: see pheicons.h
#include "pheicons.h"
#include "pheui.h"
#include <e32debug.h>
#include <bautils.h>
#include <bitdev.h>
#include <bitstd.h>
#include <SVGEngineInterfaceImpl.h>
#include <SVGRequestObserver.h>

extern TInt PheStoreSince();
static const TInt KSvgMax = 256 * 1024;        // an icon's SVG larger than this is not an icon
_LIT(KIconDir, "c:\\private\\e70157fa\\icons\\");
_LIT(KShotDir, "c:\\private\\e70157fa\\pictures\\");   // the pictures of the pages opened in this run: emptied at the start
_LIT(KOldIconDir, "c:\\data\\pheget\\icons\\");     // up to 2026-12: among the user's files, where Photos listed every icon as a picture
static const TInt KGapMs = 10;                 // between two icons (the loader runs at low priority: a touch goes first anyway)
static const TInt KCacheMax = 64;              // decoded icons kept
static const TInt KMovingMs = 150;             // wait while the list moves

static TBool IsUrl(const TDesC8& aLocation)
	{
	return aLocation.Left(7).CompareF(_L8("http://")) == 0 || aLocation.Left(8).CompareF(_L8("https://")) == 0;
	}

CPheIconLoader* CPheIconLoader::NewL(CPheCatalogueView& aView)
	{
	CPheIconLoader* self = new (ELeave) CPheIconLoader(aView);
	CleanupStack::PushL(self);
	self->ConstructL();
	CleanupStack::Pop(self);
	return self;
	}

CPheIconLoader::CPheIconLoader(CPheCatalogueView& aView)
	: CActive(CActive::EPriorityLow), iView(aView), iRow(-1)
	{
	}

void CPheIconLoader::ConstructL()
	{
	User::LeaveIfError(iFs.Connect());
	User::LeaveIfError(iTimer.CreateLocal());
	iFs.CreatePrivatePath(EDriveC);
	if (BaflUtils::PathExists(iFs, KOldIconDir) && iFs.Rename(KOldIconDir, KIconDir) != KErrNone)
		{
		CFileMan* const files = CFileMan::NewL(iFs);
		files->RmDir(KOldIconDir);
		delete files;
		}
	iFs.MkDirAll(KIconDir);
	iFs.MkDirAll(KShotDir);
	CFileMan* const pictures = CFileMan::NewL(iFs);
	TFileName all(KShotDir);
	all.Append(_L("*"));
	pictures->Delete(all);
	delete pictures;
	iJob = CPheJob::NewL(*this);
	CActiveScheduler::Add(this);
	}

CPheIconLoader::~CPheIconLoader()
	{
	Cancel();
	delete iJob;
	Drop();
	for (TInt i = 0; i < iCache.Count(); ++i)
		{
		delete iCache[i].iIcon;
		delete iCache[i].iMask;
		}
	iCache.Close();
	iTimer.Close();
	iFs.Close();
	}

void CPheIconLoader::Drop()
	{
	delete iDecoder;
	iDecoder = NULL;
	delete iSrc;
	iSrc = NULL;
	delete iSrcMask;
	iSrcMask = NULL;
	}

void CPheIconLoader::DoCancel()
	{
	iTimer.Cancel();
	if (iDecoder)
		iDecoder->Cancel();
	iState = EIdle;
	}

void CPheIconLoader::Kick()
	{
	if (iState == EIdle && !IsActive())
		Schedule(KGapMs);
	}

void CPheIconLoader::Schedule(TInt aMs)
	{
	iState = EWait;
	iTimer.After(iStatus, aMs * 1000);
	SetActive();
	}

TUint32 CPheIconLoader::Hash(const TDesC8& aUrl)
	{
	TUint32 h = 2166136261u;
	for (TInt i = 0; i < aUrl.Length(); ++i)
		h = (h ^ aUrl[i]) * 16777619u;
	return h;
	}

static CFbsBitmap* DupL(const CFbsBitmap* aSrc)
	{
	if (!aSrc)
		return NULL;
	CFbsBitmap* b = new (ELeave) CFbsBitmap;
	TInt err = b->Duplicate(aSrc->Handle());
	if (err != KErrNone)
		{
		delete b;
		User::Leave(err);
		}
	return b;
	}

// a row whose icon this run already decoded: give it a duplicate at once
TBool CPheIconLoader::FromCache(TInt aRow)
	{
	TUint32 h = Hash(iView.RowIconUrl(aRow));
	for (TInt i = 0; i < iCache.Count(); ++i)
		if (iCache[i].iHash == h)
			{
			CFbsBitmap* icon = NULL;
			CFbsBitmap* mask = NULL;
			TRAPD(err, icon = DupL(iCache[i].iIcon); mask = DupL(iCache[i].iMask));
			if (err != KErrNone)
				{
				delete icon;
				return EFalse;
				}
			iView.SetIcon(aRow, icon, mask);
			return ETrue;
			}
	return EFalse;
	}

void CPheIconLoader::Remember(const TDesC8& aUrl, const CFbsBitmap* aIcon, const CFbsBitmap* aMask)
	{
	TCached c;
	c.iHash = Hash(aUrl);
	c.iIcon = NULL;
	c.iMask = NULL;
	TRAPD(err, c.iIcon = DupL(aIcon); c.iMask = DupL(aMask));
	if (err != KErrNone || iCache.Append(c) != KErrNone)
		{
		delete c.iIcon;
		delete c.iMask;
		return;
		}
	if (iCache.Count() > KCacheMax)
		{
		delete iCache[0].iIcon;
		delete iCache[0].iMask;
		iCache.Remove(0);
		}
	}

// the cache file of an icon: a hash of its URL
void CPheIconLoader::CachePath(const TDesC8& aUrl, TDes& aPath, TBool aShot)
	{
	TUint32 h = Hash(aUrl);
	aPath = aShot ? KShotDir() : KIconDir();
	aPath.AppendNumFixedWidth(h, EHex, 8);
	const TInt n = aUrl.Length();
	aPath.Append(!aShot && n >= 4 && aUrl.Mid(n - 4).CompareF(_L8(".svg")) == 0 ? _L(".svg") : _L(".png"));
	}

namespace
	{
	// the SVG engine's callbacks: an icon fetches nothing and runs no scripts
	class TSvgQuiet : public MSvgRequestObserver
		{
	public:
		void UpdateScreen() {}
		TBool ScriptCall(const TDesC&, CSvgElementImpl*) { return EFalse; }
		TInt FetchImage(const TDesC&, RFs&, RFile&) { return KErrNotSupported; }
		TInt FetchFont(const TDesC&, RFs&, RFile&) { return KErrNotSupported; }
		void UpdatePresentation(const TInt32&) {}
		};

	void LeaveIfSvgErrorL(MSvgError* aErr)
		{
		if (aErr && aErr->HasError() && !aErr->IsWarning())
			User::Leave(aErr->SystemErrorCode() != KErrNone ? aErr->SystemErrorCode() : KErrCorrupt);
		}
	}

// the listing's SVG Tiny icon, drawn straight at the row's icon size (the steps of the icon server's SVG handler:
// UseDom with the target bitmaps, aspect ratio kept and centred, view box, Start)
void CPheIconLoader::RenderSvgL(const TDesC& aPath)
	{
	const TSize target = iView.IconSize(iRow);
	RFile f;
	User::LeaveIfError(f.Open(iFs, aPath, EFileRead | EFileShareReadersOnly));
	CleanupClosePushL(f);
	TInt size = 0;
	User::LeaveIfError(f.Size(size));
	if (size <= 0 || size > KSvgMax)
		User::Leave(KErrCorrupt);
	HBufC8* buf = HBufC8::NewLC(size);
	TPtr8 data = buf->Des();
	User::LeaveIfError(f.Read(data));
	CFbsBitmap* icon = new (ELeave) CFbsBitmap;
	CleanupStack::PushL(icon);
	User::LeaveIfError(icon->Create(target, EColor16MU));
	CFbsBitmap* mask = new (ELeave) CFbsBitmap;
	CleanupStack::PushL(mask);
	User::LeaveIfError(mask->Create(target, EGray256));
	CFbsBitmap* dummy = new (ELeave) CFbsBitmap;
	CleanupStack::PushL(dummy);
	TFontSpec spec;
	TSvgQuiet quiet;
	CSvgEngineInterfaceImpl* engine = CSvgEngineInterfaceImpl::NewL(dummy, &quiet, spec);
	CleanupStack::PushL(engine);
	engine->SetBackgroundColor(0);
	engine->SetDRMMode(EFalse);
	TInt handle = 0;
	LeaveIfSvgErrorL(engine->PrepareDom(data, handle));
	if (!handle)
		User::Leave(KErrCorrupt);
	TRAPD(err,
		LeaveIfSvgErrorL(engine->UseDom(handle, icon, mask, target, EColor16MU, EGray256));
		engine->SetPreserveAspectRatio(NULL, ESvgPreserveAspectRatio_XmidYmid, ESvgMeetOrSlice_Meet, ETrue);
		engine->ChooseViewBoxIfNotSet(handle);
		MSvgError* startErr = NULL;
		engine->Start(startErr);
		LeaveIfSvgErrorL(startErr);
		engine->UseDom(handle, NULL, NULL, TSize(0, 0), ENone, ENone));
	engine->DeleteDom(handle);
	User::LeaveIfError(err);
	CleanupStack::PopAndDestroy(2, dummy);              // engine, dummy
	CleanupStack::Pop(2, icon);                         // mask, icon
	CleanupStack::PopAndDestroy(2, &f);                 // buf, f
	if (iRow < CPheCatalogueView::KPageIcon)
		Remember(iView.RowIconUrl(iRow), icon, mask);
	iView.SetIcon(iRow, icon, mask);
	++iDone;
	if (iDone <= 3 || iDone == 12)
		RDebug::Printf("PH: [phestore] TIMING icon %d ready, SVG (row %d) at %d ms", iDone, iRow, PheStoreSince());
	}

void CPheIconLoader::RunL()
	{
	if (iState == EDecode)
		{
		TInt err = iStatus.Int();
		TInt row = iRow;
		TInt gen = iGeneration;
		iState = EIdle;
		if (iView.Wants(row, gen))
			{
			if (err == KErrNone)
				{
				TRAPD(e, CPheCatalogueView::IsShot(row) ? FinishShotL() : FinishDecodeL());
				if (e != KErrNone)
					iView.MarkIcon(row, TPheRow::EFailed);
				}
			else
				{
				TFileName path;
				CachePath(iView.RowIconUrl(row), path, CPheCatalogueView::IsShot(row));
				iFs.Delete(path);                       // a corrupt download must not stick
				iView.MarkIcon(row, TPheRow::EFailed);
				}
			}
		Drop();
		iRow = -1;
		Schedule(KGapMs);
		return;
		}
	// EWait: pick the next icon, unless the list is moving (EBusy: Kick() leaves us alone meanwhile)
	iState = EBusy;
	if (iView.Moving())
		{
		Schedule(KMovingMs);
		return;
		}
	TInt row = iView.PickIconRow();
	if (row < 0)
		{
		iView.EvictFarIcons();
		iState = EIdle;
		return;                                         // nothing to do until the next Kick
		}
	if (row < CPheCatalogueView::KPageIcon && FromCache(row))
		{
		Schedule(0);
		return;
		}
	iRow = row;
	iTries = 0;
	iGeneration = iView.GenerationOf(row);
	if (iDone < 3 || iDone == 12)
		RDebug::Printf("PH: [phestore] icon: row %d picked (%d done) at %d ms", row, iDone, PheStoreSince());
	iView.MarkIcon(row, TPheRow::ELoading);
	TBuf8<256> url(iView.RowIconUrl(row).Left(256));
	TFileName path;
	CachePath(url, path, CPheCatalogueView::IsShot(row));
	if (!BaflUtils::FileExists(iFs, path))
		{
		if (IsUrl(url) && iNetDown)
			{
			iView.MarkIcon(row, TPheRow::EFailed);
			Schedule(0);
			return;
			}
		TFileName loc;
		loc.Copy(url);
		iPath = path;
		iState = EFetch;                              // a download thread does it; JobDone continues
		if (iJob->Start(0, CPheJob::EFetch, loc, path) != KErrNone)
			{
			iView.MarkIcon(row, TPheRow::EFailed);
			Schedule(KGapMs);
			}
		return;
		}
	Decode(path);
	}

// the icon is in the cache: decode it
void CPheIconLoader::Decode(const TDesC& aPath)
	{
	TInt row = iRow;
	const TInt n = aPath.Length();
	if (n >= 4 && aPath.Mid(n - 4).CompareF(_L(".svg")) == 0)
		{
		TRAPD(err, RenderSvgL(aPath));
		if (err != KErrNone)
			{
			RDebug::Printf("PH: [phestore] icon: row %d SVG failed (%d)", row, err);
			iFs.Delete(aPath);
			iView.MarkIcon(row, TPheRow::EFailed);
			}
		iRow = -1;
		Schedule(KGapMs);
		return;
		}
	TRAPD(err, StartDecodeL(aPath));
	if (err != KErrNone)
		{
		iFs.Delete(aPath);
		iView.MarkIcon(row, TPheRow::EFailed);
		Drop();
		Schedule(KGapMs);
		}
	}

void CPheIconLoader::JobDone(TInt /*aId*/, TInt aResult)
	{
	if (iState != EFetch)
		return;
	iState = EBusy;
	TInt row = iRow;
	if (!iView.Wants(row, iGeneration))
		{
		Schedule(KGapMs);
		return;
		}
	if (aResult != KErrNone)
		{
		// one more try on a fresh connection: a single failed handshake (a stale cached TLS session, a link that was
		// still coming up) must not leave the row without its icon until the app is restarted
		if (++iTries < 2)
			{
			TFileName loc;
			loc.Copy(iView.RowIconUrl(row).Left(256));
			RDebug::Printf("PH: [phestore] icon: row %d fetch failed (%d), trying again", row, aResult);
			iState = EFetch;
			if (iJob->Start(0, CPheJob::EFetch, loc, iPath) == KErrNone)
				return;
			iState = EBusy;
			}
		TBuf8<8> head(iView.RowIconUrl(row).Left(8));
		if (IsUrl(head))
			iNetDown = ETrue;
		iView.MarkIcon(row, TPheRow::EFailed);
		Schedule(KGapMs);
		return;
		}
	Decode(iPath);
	}

void CPheIconLoader::StartDecodeL(const TDesC& aPath)
	{
	Drop();
	iDecoder = CImageDecoder::FileNewL(iFs, aPath, CImageDecoder::EOptionNone);
	TFrameInfo info = iDecoder->FrameInfo(0);
	iSrc = new (ELeave) CFbsBitmap;
	User::LeaveIfError(iSrc->Create(info.iOverallSizeInPixels, EColor16MU));
	if (info.iFlags & TFrameInfo::ETransparencyPossible)
		{
		iSrcMask = new (ELeave) CFbsBitmap;
		User::LeaveIfError(iSrcMask->Create(info.iOverallSizeInPixels, (info.iFlags & TFrameInfo::EAlphaChannel) ? EGray256 : EGray2));
		iDecoder->Convert(&iStatus, *iSrc, *iSrcMask, 0);
		}
	else
		iDecoder->Convert(&iStatus, *iSrc, 0);
	iState = EDecode;
	SetActive();
	}

// a smaller copy in which every pixel is the average of those it stands for
static void ShrinkL(const CFbsBitmap& aFrom, CFbsBitmap& aTo)
	{
	const TSize from = aFrom.SizeInPixels();
	const TSize to = aTo.SizeInPixels();
	TUint32* const line = new (ELeave) TUint32[from.iWidth + to.iWidth * 4];
	CleanupArrayDeletePushL(line);
	TUint32* const sum = line + from.iWidth;        // blue, green, red, count of each pixel of the row being made
	TPtr8 in(reinterpret_cast<TUint8*>(line), from.iWidth * 4, from.iWidth * 4);
	for (TInt y = 0; y < to.iHeight; ++y)
		{
		const TInt top = y * from.iHeight / to.iHeight;
		const TInt bottom = Max(top + 1, (y + 1) * from.iHeight / to.iHeight);
		Mem::FillZ(sum, to.iWidth * 4 * sizeof(TUint32));
		for (TInt sy = top; sy < bottom; ++sy)
			{
			aFrom.GetScanLine(in, TPoint(0, sy), from.iWidth, EColor16MU);
			for (TInt x = 0; x < to.iWidth; ++x)
				{
				const TInt left = x * from.iWidth / to.iWidth;
				const TInt right = Max(left + 1, (x + 1) * from.iWidth / to.iWidth);
				TUint32* const s = sum + x * 4;
				for (TInt sx = left; sx < right; ++sx)
					{
					const TUint32 p = line[sx];
					s[0] += p & 0xff;
					s[1] += (p >> 8) & 0xff;
					s[2] += (p >> 16) & 0xff;
					++s[3];
					}
				}
			}
		for (TInt x = 0; x < to.iWidth; ++x)
			{
			const TUint32* const s = sum + x * 4;
			const TUint32 n = s[3];
			sum[x] = 0xff000000u | ((s[2] + n / 2) / n) << 16 | ((s[1] + n / 2) / n) << 8 | (s[0] + n / 2) / n;
			}
		TPtr8 out(reinterpret_cast<TUint8*>(sum), to.iWidth * 4, to.iWidth * 4);
		aTo.SetScanLine(out, y);
		}
	CleanupStack::PopAndDestroy(line);
	}

void CPheIconLoader::FinishShotL()
	{
	const TSize size = iView.ShotSize(iRow, iSrc->SizeInPixels());
	CFbsBitmap* picture = iSrc;
	if (size != iSrc->SizeInPixels())
		{
		picture = new (ELeave) CFbsBitmap;
		CleanupStack::PushL(picture);
		User::LeaveIfError(picture->Create(size, EColor16MU));
		if (size.iWidth <= iSrc->SizeInPixels().iWidth && size.iHeight <= iSrc->SizeInPixels().iHeight)
			ShrinkL(*iSrc, *picture);
		else
			{
			CFbsBitmapDevice* dev = CFbsBitmapDevice::NewL(picture);
			CleanupStack::PushL(dev);
			CFbsBitGc* gc = NULL;
			User::LeaveIfError(dev->CreateContext(gc));
			gc->DrawBitmap(TRect(size), iSrc);
			delete gc;
			CleanupStack::PopAndDestroy(dev);
			}
		CleanupStack::Pop(picture);
		}
	else
		iSrc = NULL;
	iView.SetShot(iRow, picture);
	RDebug::Printf("PH: [phestore] picture %x: %dx%d at %d ms", iRow, size.iWidth, size.iHeight, PheStoreSince());
	}

// scale the decoded picture (and its mask) to the row's icon size
void CPheIconLoader::FinishDecodeL()
	{
	TSize target = iView.IconSize(iRow);
	TRect srcRect(iSrc->SizeInPixels());
	CFbsBitmap* icon = new (ELeave) CFbsBitmap;
	CleanupStack::PushL(icon);
	User::LeaveIfError(icon->Create(target, EColor16MU));
	{
	CFbsBitmapDevice* dev = CFbsBitmapDevice::NewL(icon);
	CleanupStack::PushL(dev);
	CFbsBitGc* gc = NULL;
	User::LeaveIfError(dev->CreateContext(gc));
	gc->DrawBitmap(TRect(target), iSrc, srcRect);
	delete gc;
	CleanupStack::PopAndDestroy(dev);
	}
	CFbsBitmap* mask = NULL;
	if (iSrcMask)
		{
		mask = new (ELeave) CFbsBitmap;
		CleanupStack::PushL(mask);
		User::LeaveIfError(mask->Create(target, iSrcMask->DisplayMode()));
		CFbsBitmapDevice* dev = CFbsBitmapDevice::NewL(mask);
		CleanupStack::PushL(dev);
		CFbsBitGc* gc = NULL;
		User::LeaveIfError(dev->CreateContext(gc));
		gc->DrawBitmap(TRect(target), iSrcMask, TRect(iSrcMask->SizeInPixels()));
		delete gc;
		CleanupStack::PopAndDestroy(dev);
		CleanupStack::Pop(mask);
		}
	CleanupStack::Pop(icon);
	if (iRow < CPheCatalogueView::KPageIcon)
		Remember(iView.RowIconUrl(iRow), icon, mask);
	iView.SetIcon(iRow, icon, mask);
	++iDone;
	if (iDone <= 3 || iDone == 12)
		RDebug::Printf("PH: [phestore] TIMING icon %d ready (row %d) at %d ms", iDone, iRow, PheStoreSince());
	}
