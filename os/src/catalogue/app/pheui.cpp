// Copyright The Phorepoc Authors
// SPDX-License-Identifier: AGPL-3.0-only

// pheui.cpp -- OURS: see pheui.h
#include "pheui.h"
#include <hal.h>
#include <e32math.h>
#include <eikenv.h>
#include <coemain.h>
#include <w32std.h>
#include <phestore.rsg>

static TInt FastFreq()
	{
	static TInt f = 0;
	if (!f && (HAL::Get(HAL::EFastCounterFrequency, f) != KErrNone || f <= 0))
		f = 1000000;
	return f;
	}

// ---- palette
static const TRgb KPage(0xf1, 0xf1, 0xf1);
static const TRgb KText(0x28, 0x28, 0x28);
static const TRgb KText2(0x66, 0x66, 0x66);
static const TRgb KTextLight(0x99, 0x99, 0x99);
static const TRgb KBlue(0x4d, 0x8e, 0xcc);
static const TRgb KRed(0xe4, 0x34, 0x30);
static const TRgb KPressed(0x10, 0x80, 0xdd);
static const TRgb KDivider(0xd9, 0xd9, 0xd9);
static const TRgb KWhite(0xff, 0xff, 0xff);

static const TInt KPressDelayMs = 150;
static const TInt KTickUs = 16000;           // 60 frames a second while something moves (a frame renders in ~9 ms)
static const TInt KIconWindow = 15;          // rows each side of the viewport that may hold an icon
static const TInt KKeepWindow = 30;

static const TInt KCos[12] = { 1000, 866, 500, 0, -500, -866, -1000, -866, -500, 0, 500, 866 };
static const TInt KSin[12] = { 0, 500, 866, 1000, 866, 500, 0, -500, -866, -1000, -866, -500 };

static TRgb Lerp(TRgb aA, TRgb aB, TInt aNum, TInt aDen)
	{
	if (aDen <= 0)
		return aA;
	return TRgb(aA.Red() + (aB.Red() - aA.Red()) * aNum / aDen,
				aA.Green() + (aB.Green() - aA.Green()) * aNum / aDen,
				aA.Blue() + (aB.Blue() - aA.Blue()) * aNum / aDen);
	}

// ---- construction

CPheCatalogueView* CPheCatalogueView::NewL(const TRect& aRect, MPheCatalogueUi& aUi)
	{
	CPheCatalogueView* self = new (ELeave) CPheCatalogueView(aUi);
	CleanupStack::PushL(self);
	self->ConstructL(aRect);
	CleanupStack::Pop(self);
	return self;
	}

void CPheCatalogueView::ConstructL(const TRect& aRect)
	{
	iSel = -1;
	iPressRow = -1;
	iDetailRow = -1;
	iShotOpen = -1;
	iShotSel = -1;
	iShotPress = -1;
	iDProgress = -1;
	iMode = EList;
	iLoad = ELoading;
	iBarDown = -1;
	CreateWindowL();
	// no background: Draw covers every pixel from iFrame. WSERV's default white clear ran before each DrawNow (the
	// 33 ms loading spinner, drags) and a busy start showed it -- white flashes while scrolling during the refresh
	Window().SetBackgroundColor();
	Window().SetPointerGrab(ETrue);
	EnableDragEvents();
	iTimer = CPeriodic::NewL(CActive::EPriorityStandard);
	SetRect(aRect);                                // (SizeChanged: fonts, frame, first render)
	ActivateL();
	}

CPheCatalogueView::~CPheCatalogueView()
	{
	delete iTimer;
	delete iBannerBmp[0];
	delete iBannerBmp[1];
	delete iWelcome;
	delete iWelcomeSub;
	ClearRows();
	iRows.Close();
	ClearShots();
	iShots.Close();
	ClearSources();
	iSrc.Close();
	delete iSrcTitle;
	delete iSrcStatus;
	delete iLoadMsg;
	delete iPageTitle;
	delete iPageEmpty;
	delete iDTitle;
	delete iDMeta;
	delete iDBody;
	delete iDButton;
	delete iDStatus;
	delete iFrameGc;
	delete iFrameDev;
	delete iFrame;
	delete iShownGc;
	delete iShownDev;
	delete iShown;
	CWsScreenDevice* dev = CEikonEnv::Static()->ScreenDevice();
	CFont* fonts[8] = { iFTitle, iFInfo, iFSmall, iFHeader, iFButton, iFWelcome, iFWelcomeSub, iFWelcomeSmall };
	for (TInt i = 0; i < 8; ++i)
		if (fonts[i])
			dev->ReleaseFont(fonts[i]);
	}

CFont* CPheCatalogueView::MakeFont(TInt aPixels, TBool aBold)
	{
	TFontSpec spec = CEikonEnv::Static()->NormalFont()->FontSpecInTwips();
	spec.iHeight = aPixels;                         // (GetNearestFontInPixels reads it as pixels)
	spec.iFontStyle.SetStrokeWeight(aBold ? EStrokeWeightBold : EStrokeWeightNormal);
	CFont* font = NULL;
	if (CEikonEnv::Static()->ScreenDevice()->GetNearestFontInPixels(font, spec) != KErrNone)
		return NULL;
	return font;
	}

void CPheCatalogueView::SizeChanged()
	{
	TRAP_IGNORE(LayoutL());
	}

void CPheCatalogueView::LayoutL()
	{
	TSize size = Rect().Size();
	if (size.iWidth <= 0 || size.iHeight <= 0)
		return;
	TInt base = Min(size.iWidth, size.iHeight);
	iScale = base * 256 / 360;
	if (iScale < 128)
		iScale = 128;
	iHeaderH = Sc(64);
	SetHome(iHome);                                  // (the banner height follows the scale)
	iBarH = Sc(56);
	iRowH = Sc(83);
	iSrcRowH = Sc(68);
	iSrcZoneW = Sc(100);
	iIconPx = Sc(66);
	iMargin = Sc(12);
	CWsScreenDevice* dev = CEikonEnv::Static()->ScreenDevice();
	CFont** fonts[8] = { &iFTitle, &iFInfo, &iFSmall, &iFHeader, &iFButton, &iFWelcome, &iFWelcomeSub, &iFWelcomeSmall };
	for (TInt i = 0; i < 8; ++i)
		if (*fonts[i])
			{
			dev->ReleaseFont(*fonts[i]);
			*fonts[i] = NULL;
			}
	iFTitle = MakeFont(Sc(22), EFalse);
	iFInfo = MakeFont(Sc(18), EFalse);
	iFSmall = MakeFont(Sc(15), EFalse);
	iFHeader = MakeFont(Sc(26), ETrue);
	iFButton = MakeFont(Sc(22), EFalse);
	iFWelcome = MakeFont(Sc(22), ETrue);
	iFWelcomeSub = MakeFont(Sc(16), EFalse);
	iFWelcomeSmall = MakeFont(Sc(20), ETrue);
	if (!iFTitle || !iFInfo || !iFSmall || !iFHeader || !iFButton || !iFWelcome || !iFWelcomeSub)
		User::Leave(KErrNotFound);
	iAscTitle = iFTitle->AscentInPixels();
	iAscInfo = iFInfo->AscentInPixels();
	iAscSmall = iFSmall->AscentInPixels();
	iAscHeader = iFHeader->AscentInPixels();

	if (!iFrame || iFrame->SizeInPixels() != size)
		{
		delete iFrameGc;
		iFrameGc = NULL;
		delete iFrameDev;
		iFrameDev = NULL;
		delete iFrame;
		iFrame = NULL;
		iFrame = new (ELeave) CFbsBitmap;
		User::LeaveIfError(iFrame->Create(size, CEikonEnv::Static()->ScreenDevice()->DisplayMode()));
		iFrameDev = CFbsBitmapDevice::NewL(iFrame);
		User::LeaveIfError(iFrameDev->CreateContext(iFrameGc));
		delete iShownGc;
		iShownGc = NULL;
		delete iShownDev;
		iShownDev = NULL;
		delete iShown;
		iShown = NULL;
		iShown = new (ELeave) CFbsBitmap;
		User::LeaveIfError(iShown->Create(size, CEikonEnv::Static()->ScreenDevice()->DisplayMode()));
		iShownDev = CFbsBitmapDevice::NewL(iShown);
		User::LeaveIfError(iShownDev->CreateContext(iShownGc));
		}
	if (iMode == EDetails)
		{
		// re-wrap the body for the new width happens in RenderDetails (it wraps every frame it is shown: short text)
		}
	ScrollTo(iOffset);
	Render();
	}

// ---- rows

void CPheCatalogueView::ClearRow(TPheRow* aRow)
	{
	delete aRow->iName;
	delete aRow->iInfo;
	delete aRow->iTag;
	delete aRow->iIconUrl;
	delete aRow->iIcon;
	delete aRow->iMask;
	delete aRow;
	}

void CPheCatalogueView::ClearRows()
	{
	for (TInt i = 0; i < iRows.Count(); ++i)
		ClearRow(iRows[i]);
	iRows.Reset();
	++iGeneration;
	ResetScroll();
	iSel = -1;
	}

// the list starts at its top: the integer and the float offset together (the fling/drag code runs from the float one,
// so a stale value would put the first frame of the new page at the old scroll position), no fling left over
void CPheCatalogueView::ResetScroll()
	{
	iOffset = 0;
	iOffsetF = 0;
	iFling = EFalse;
	}

void CPheCatalogueView::AddRowL(const TDesC& aName, const TDesC& aInfo, const TDesC& aTag, TInt aState, const TDesC8& aIconUrl)
	{
	TPheRow* row = new (ELeave) TPheRow;
	Mem::FillZ(row, sizeof(TPheRow));
	TRAPD(err,
		row->iName = aName.AllocL();
		row->iInfo = aInfo.AllocL();
		row->iTag = aTag.AllocL();
		row->iIconUrl = aIconUrl.AllocL();
		row->iState = aState;
		iRows.AppendL(row));
	if (err != KErrNone)
		{
		ClearRow(row);
		User::Leave(err);
		}
	}

void CPheCatalogueView::UpdateRow(TInt aRow, TInt aState)
	{
	if (aRow >= 0 && aRow < iRows.Count())
		iRows[aRow]->iState = aState;
	}

void CPheCatalogueView::SetLoad(TLoad aLoad, const TDesC& aMessage)
	{
	iLoad = aLoad;
	delete iLoadMsg;
	iLoadMsg = aMessage.Alloc();
	if (aLoad == ELoading)
		StartTicking();
	Redraw();
	}

// the frame cost, logged every 60 frames: render (into iFrame) and the push to the screen (DrawNow), mean and worst
// (User::FastCounter is 32 bits and wraps: differences are taken unsigned, then scaled)
static TInt FastDeltaUs(TUint32 aFrom, TUint32 aTo)
	{
	return TInt(TInt64(TUint32(aTo - aFrom)) * 1000000 / FastFreq());
	}
// Home has no title line: the banner (header height + iPad) is the title, and the left bar button closes the app
void CPheCatalogueView::SetHome(TBool aHome)
	{
	iHome = aHome;
	if (aHome)
		LoadBanner();
	// the art's own shape at the screen's width (360x130 portrait, 640x130 landscape)
	TInt w = Rect().Width();
	TInt bh = w > Rect().Height() ? w * 130 / 640 : w * 130 / 360;
	iPad = aHome ? Max(0, bh - iHeaderH) : 0;
	}

// word-wrapped text from the top aY (advanced past the last line), lines broken at spaces within aWidth
void CPheCatalogueView::DrawWrapped(const TDesC& aText, const CFont& aFont, TInt aX, TInt& aY, TInt aWidth, TRgb aColour)
	{
	TInt lineH = aFont.HeightInPixels() + Sc(3);
	TInt asc = aFont.AscentInPixels();
	TPtrC rest(aText);
	while (rest.Length() > 0)
		{
		TInt fit = aFont.TextCount(rest, aWidth);
		if (fit <= 0)
			fit = 1;
		TInt cut = fit;
		if (fit < rest.Length())
			{
			TInt sp = rest.Left(fit + 1).LocateReverse(' ');
			if (sp > 0)
				cut = sp;
			}
		Text(rest.Left(cut), aFont, aX, aY + asc, aColour);
		aY += lineH;
		rest.Set(rest.Mid(cut));
		while (rest.Length() > 0 && rest[0] == ' ')
			rest.Set(rest.Mid(1));
		}
	}

// the banner art (our own, data/make_banner.py): an open catalogue on the right, no words in the picture; the welcome
// text is drawn beside it from the resource strings. Loaded once; missing art = a plain blue band (text still drawn)
void CPheCatalogueView::LoadBanner()
	{
	_LIT(KBannerMbm, ":\\resource\\apps\\phestore_banner.mbm");
	// the drive the app runs from (a Catalogue SIS on C: or E:), then the ROM
	TFileName exe(RProcess().FileName());
	TChar drives[2] = { exe.Length() ? TChar(exe[0]) : TChar('z'), TChar('z') };
	for (TInt i = 0; i < 2; ++i)
		{
		if (iBannerBmp[i])
			continue;
		for (TInt d = 0; d < 2 && !iBannerBmp[i]; ++d)
			{
			TFileName path;
			path.Append(drives[d]);
			path.Append(KBannerMbm);
			CFbsBitmap* b = new CFbsBitmap;
			if (b && b->Load(path, i) == KErrNone)
				iBannerBmp[i] = b;
			else
				delete b;
			}
		}
	// the welcome text: real, localisable strings (phestore.loc), drawn by DrawBanner beside the art
	if (!iWelcome)
		TRAP_IGNORE(iWelcome = CCoeEnv::Static()->AllocReadResourceL(R_PHESTORE_WELCOME));
	if (!iWelcomeSub)
		TRAP_IGNORE(iWelcomeSub = CCoeEnv::Static()->AllocReadResourceL(R_PHESTORE_WELCOME_SUB));
	}

// the lines DrawWrapped breaks aText into
TInt CPheCatalogueView::WrappedLines(const TDesC& aText, const CFont& aFont, TInt aWidth) const
	{
	TInt n = 0;
	TPtrC rest(aText);
	while (rest.Length() > 0)
		{
		TInt fit = aFont.TextCount(rest, aWidth);
		if (fit <= 0)
			fit = 1;
		TInt cut = fit;
		if (fit < rest.Length())
			{
			TInt sp = rest.Left(fit + 1).LocateReverse(' ');
			if (sp > 0)
				cut = sp;
			}
		++n;
		rest.Set(rest.Mid(cut));
		while (rest.Length() > 0 && rest[0] == ' ')
			rest.Set(rest.Mid(1));
		}
	return n;
	}

// the welcome banner on the home page: the whole top of the screen, Home's title.
// aY = its top (0 at rest, up to -iPad when scrolled: its last header-high strip stays as the page's top bar)
void CPheCatalogueView::DrawBanner(TInt aY)
	{
	TInt w = Rect().Width();
	TInt h = iHeaderH + iPad;
	TBool land = w > Rect().Height();
	CFbsBitmap* b = iBannerBmp[land ? 1 : 0];
	if (b)
		iFrameGc->DrawBitmap(TRect(0, aY, w, aY + h), b);
	else
		FillGradient(TRect(0, aY, w, aY + h), TRgb(0x30, 0x6e, 0xbd), TRgb(0x15, 0x25, 0x9a));
	// the welcome line and its subline, left of the catalogue art (make_banner.py keeps the art in the right
	// 136/360 of the portrait picture, 176/640 of the landscape one), wrapped and centred in the band's height
	TInt artW = land ? w * 176 / 640 : w * 136 / 360;
	TInt x = Sc(18);
	TInt tw = w - artW - x - Sc(4);
	if (tw <= 0 || !iFWelcome || !iFWelcomeSub || !iFWelcomeSmall)
		return;
	const TDesC& t1 = iWelcome ? static_cast<const TDesC&>(*iWelcome) : KNullDesC();
	const TDesC& t2 = iWelcomeSub ? static_cast<const TDesC&>(*iWelcomeSub) : KNullDesC();
	// a narrow band (360 portrait) wraps the title: the smaller pair (20 bold / 15) keeps four lines clear of the edges
	const CFont* f1 = iFWelcome;
	const CFont* f2 = iFWelcomeSub;
	if (WrappedLines(t1, *f1, tw) > 1)
		{
		f1 = iFWelcomeSmall;
		f2 = iFSmall;
		}
	TInt l1 = f1->HeightInPixels() + Sc(2), l2 = f2->HeightInPixels() + Sc(2);
	TInt gap = t1.Length() && t2.Length() ? Sc(5) : 0;
	TInt th = WrappedLines(t1, *f1, tw) * l1 + gap + WrappedLines(t2, *f2, tw) * l2;
	TInt y = aY + Max(Sc(6), (h - th) / 2);
	DrawWrapped(t1, *f1, x, y, tw, KRgbWhite);
	y += gap;
	DrawWrapped(t2, *f2, x, y, tw, TRgb(0xd6, 0xe4, 0xf7));
	}

void CPheCatalogueView::Redraw()
	{
	if (!iFrame)
		return;
	const TUint32 t0 = User::FastCounter();
	Render();
	const TUint32 t1 = User::FastCounter();
	if (IsActivated() && IsVisible())
		DrawNow();
	const TUint32 t2 = User::FastCounter();
	TInt r = FastDeltaUs(t0, t1), d = FastDeltaUs(t1, t2);
	iPerfR += r;
	iPerfD += d;
	iPerfRMax = Max(iPerfRMax, r);
	iPerfDMax = Max(iPerfDMax, d);
	if (++iPerfN == 60)
		{
		RDebug::Printf("PH: [phestore] TIMING frame: render %d us (max %d), draw %d us (max %d) over 60", TInt(iPerfR / 60), iPerfRMax, TInt(iPerfD / 60), iPerfDMax);
		iPerfN = 0;
		iPerfR = iPerfD = 0;
		iPerfRMax = iPerfDMax = 0;
		}
	}

// ---- details data

void CPheCatalogueView::ShowDetailsL(TInt aRow, const TDesC& aTitle, const TDesC& aMeta, const TDesC& aBody, const TDesC& aButton, TBool aButtonOn)
	{
	HBufC* t = aTitle.AllocLC();
	HBufC* m = aMeta.AllocLC();
	HBufC* b = aBody.AllocLC();
	HBufC* bt = aButton.AllocLC();
	delete iDTitle; iDTitle = t;
	delete iDMeta; iDMeta = m;
	delete iDBody; iDBody = b;
	delete iDButton; iDButton = bt;
	CleanupStack::Pop(4);
	delete iDStatus;
	iDStatus = NULL;
	iDProgress = -1;
	iDOpen = iDRemove = EFalse;
	iDExtraDown = 0;
	iDButtonOn = aButtonOn;
	iDButtonDown = EFalse;
	iDetailRow = aRow;
	if (iMode == EList)
		iListOffset = iOffset;
	iMode = EDetails;
	iFling = EFalse;
	iOffsetF = 0;
	iOffset = 0;
	Redraw();
	}

void CPheCatalogueView::SetDetailsStatus(const TDesC& aStatus, TBool aError, TInt aProgress)
	{
	delete iDStatus;
	iDStatus = aStatus.Length() ? aStatus.Alloc() : NULL;
	iDStatusError = aError;
	iDProgress = aProgress;
	if (aProgress == KProgressBusy)
		StartTicking();                             // (Tick moves the bar while it is shown)
	Redraw();
	}

void CPheCatalogueView::SetDetailsExtras(TBool aOpen, TBool aRemove)
	{
	iDOpen = aOpen;
	iDRemove = aRemove;
	Redraw();
	}

void CPheCatalogueView::SetUpdateCount(TInt aCount)
	{
	if (aCount == iUpdateCount)
		return;
	iUpdateCount = aCount;
	Redraw();
	}

// the Updates tab's count: a red disc (a pill from two digits) with the number in white, at the glyph's top right
void CPheCatalogueView::DrawBadge(const TPoint& aCentre, TInt aCount)
	{
	TBuf<8> num;
	if (aCount > 99)
		num.Copy(_L("99+"));
	else
		num.Num(aCount);
	const CFont& f = *iFSmall;
	TInt hgt = Max(Sc(18), f.HeightInPixels() + Sc(2));
	TInt wid = Max(hgt, f.TextWidthInPixels(num) + Sc(10));
	TRect r(TPoint(aCentre.iX - wid / 2, aCentre.iY - hgt / 2), TSize(wid, hgt));
	iFrameGc->SetPenStyle(CGraphicsContext::ESolidPen);
	iFrameGc->SetPenColor(TRgb(0x1c, 0x1c, 0x1c));    // a thin ring in the bar's colour keeps it off the glyph
	iFrameGc->SetBrushStyle(CGraphicsContext::ESolidBrush);
	iFrameGc->SetBrushColor(KRed);
	iFrameGc->DrawRoundRect(r, TSize(hgt / 2, hgt / 2));
	iFrameGc->SetBrushStyle(CGraphicsContext::ENullBrush);
	Text(num, f, r.iTl.iX + (wid - f.TextWidthInPixels(num)) / 2,
		r.iTl.iY + (hgt + f.AscentInPixels() - f.DescentInPixels()) / 2, KWhite);
	}

// the bin: a lid with its handle, a can narrowing to the bottom, two ribs (one round 2-px stroke, as the bar glyphs)
void CPheCatalogueView::DrawBin(const TRect& aRect, TBool aPressed)
	{
	TRgb ink = aPressed ? KWhite : KRed;
	iFrameGc->SetPenStyle(CGraphicsContext::ENullPen);
	iFrameGc->SetBrushStyle(CGraphicsContext::ESolidBrush);
	iFrameGc->SetBrushColor(aPressed ? KRed : TRgb(0xe6, 0xe6, 0xe6));
	iFrameGc->DrawRoundRect(aRect, TSize(Sc(8), Sc(8)));
	iFrameGc->SetBrushStyle(CGraphicsContext::ENullBrush);
	iFrameGc->SetPenStyle(CGraphicsContext::ESolidPen);
	TInt pw = Max(2, Sc(3));
	iFrameGc->SetPenSize(TSize(pw, pw));
	iFrameGc->SetPenColor(ink);
	TPoint c = aRect.Center();
	TInt h = Sc(12);
	TInt lid = c.iY - h * 6 / 10;
	iFrameGc->DrawLine(TPoint(c.iX - h, lid), TPoint(c.iX + h, lid));
	iFrameGc->DrawLine(TPoint(c.iX - h / 3, lid), TPoint(c.iX - h / 3, lid - h / 3));
	iFrameGc->DrawLine(TPoint(c.iX - h / 3, lid - h / 3), TPoint(c.iX + h / 3, lid - h / 3));
	iFrameGc->DrawLine(TPoint(c.iX + h / 3, lid - h / 3), TPoint(c.iX + h / 3, lid));
	TInt top = lid + Sc(3), bot = c.iY + h;
	iFrameGc->DrawLine(TPoint(c.iX - h * 8 / 10, top), TPoint(c.iX - h * 6 / 10, bot));
	iFrameGc->DrawLine(TPoint(c.iX - h * 6 / 10, bot), TPoint(c.iX + h * 6 / 10, bot));
	iFrameGc->DrawLine(TPoint(c.iX + h * 6 / 10, bot), TPoint(c.iX + h * 8 / 10, top));
	iFrameGc->DrawLine(TPoint(c.iX - h / 4, top + Sc(4)), TPoint(c.iX - h / 4, bot - Sc(4)));
	iFrameGc->DrawLine(TPoint(c.iX + h / 4, top + Sc(4)), TPoint(c.iX + h / 4, bot - Sc(4)));
	iFrameGc->SetPenSize(TSize(1, 1));
	}

void CPheCatalogueView::SetDetailsButton(const TDesC& aButton, TBool aEnabled)
	{
	HBufC* b = aButton.Alloc();
	if (b)
		{
		delete iDButton;
		iDButton = b;
		}
	iDButtonOn = aEnabled;
	Redraw();
	}

void CPheCatalogueView::ShowList()
	{
	ClearShots();
	iMode = EList;
	iFling = EFalse;
	iOffset = iListOffset;
	iOffsetF = iOffset;
	ScrollTo(iOffset);
	Redraw();
	iUi.UiIconWanted();
	}

// ---- the Sources page data

void CPheCatalogueView::ClearSources()
	{
	for (TInt i = 0; i < iSrc.Count(); ++i)
		{
		delete iSrc[i]->iTitle;
		delete iSrc[i]->iInfo;
		delete iSrc[i];
		}
	iSrc.Reset();
	iFlash = EFalse;             // (a press on a row that is gone)
	iPressRow = -1;
	}

void CPheCatalogueView::AddSourceRowL(TPheSrc::TKind aKind, const TDesC& aTitle, const TDesC& aInfo, TBool aOn, TBool aEnabled)
	{
	TPheSrc* s = new (ELeave) TPheSrc;
	Mem::FillZ(s, sizeof(TPheSrc));
	TRAPD(err,
		s->iKind = aKind;
		s->iTitle = aTitle.AllocL();
		s->iInfo = aInfo.AllocL();
		s->iOn = aOn;
		s->iEnabled = aEnabled;
		iSrc.AppendL(s));
	if (err != KErrNone)
		{
		delete s->iTitle;
		delete s->iInfo;
		delete s;
		User::Leave(err);
		}
	}

void CPheCatalogueView::SetSourcesStatus(const TDesC& aStatus, TBool aError)
	{
	delete iSrcStatus;
	iSrcStatus = aStatus.Length() ? aStatus.Alloc() : NULL;
	iSrcStatusError = aError;
	if (iMode == ESources)
		Redraw();
	}

// Shows the page; coming from the list it remembers the list's place (ShowList returns there). The rows are the
// application's to keep current (ClearSources / AddSourceRowL, then Redraw).
void CPheCatalogueView::SetSourcesTitle(const TDesC& aTitle)
	{
	delete iSrcTitle;
	iSrcTitle = aTitle.Length() ? aTitle.Alloc() : NULL;
	}

void CPheCatalogueView::ShowSources()
	{
	if (iMode == EList)
		iListOffset = iOffset;
	iMode = ESources;
	iFling = EFalse;
	iTab = 0;
	iSel = -1;
	iSelShown = EFalse;
	iOffsetF = 0;
	iOffset = 0;
	Redraw();
	}

// ---- geometry

TInt CPheCatalogueView::ContentHeight() const
	{
	if (iMode == EDetails)
		return iDContentH;
	if (iMode == ESources)
		return iSrc.Count() * iSrcRowH + Sc(40);      // (room for the status line)
	return iPad + iRows.Count() * iRowH + Sc(8);
	}

TInt CPheCatalogueView::MaxOffset() const
	{
	TInt max = ContentHeight() - (ViewH() - iHeaderH);
	return max > 0 ? max : 0;
	}

void CPheCatalogueView::ScrollTo(TInt aOffset)
	{
	TInt max = MaxOffset();
	if (aOffset > max)
		aOffset = max;
	if (aOffset < 0)
		aOffset = 0;
	iOffset = aOffset;
	iOffsetF = aOffset;
	}

TInt CPheCatalogueView::RowAt(TInt aY) const
	{
	if (iMode == ESources)
		{
		if (aY < iHeaderH || aY >= ViewH() || iSrcRowH <= 0)
			return -1;
		TInt s = (aY - iHeaderH + iOffset) / iSrcRowH;
		return (s >= 0 && s < iSrc.Count()) ? s : -1;
		}
	if (iMode != EList || aY < iHeaderH || aY >= ViewH() || iRowH <= 0)
		return -1;
	TInt y = aY - iHeaderH + iOffset - iPad;
	if (y < 0)
		return -1;                                  // the banner
	TInt r = y / iRowH;
	return (r >= 0 && r < iRows.Count()) ? r : -1;
	}

void CPheCatalogueView::EnsureVisible(TInt aRow)
	{
	TInt top = ListPad() + aRow * Stride();
	TInt viewH = ViewH() - iHeaderH;
	if (top < iOffset)
		ScrollTo(top);
	else if (top + Stride() > iOffset + viewH)
		ScrollTo(top + Stride() - viewH);
	}

// ---- icons

TBool CPheCatalogueView::Moving() const
	{
	return iFling || iShotVel != 0 || (iDown && (iDragging || iShotDrag));
	}

TInt CPheCatalogueView::PickIconRow() const
	{
	if (iMode == EDetails)
		return PickShot();
	if (iMode != EList || iRows.Count() == 0 || iRowH <= 0)
		return -1;
	TInt viewH = ViewH() - iHeaderH;
	TInt first = Max(0, iOffset - iPad) / iRowH;
	TInt last = Max(0, iOffset + viewH - iPad) / iRowH;
	TInt centre = (first + last) / 2;
	// the visible rows first (nearest the middle), then the window around them
	for (TInt d = 0; d <= (last - first) / 2 + KIconWindow; ++d)
		{
		TInt cand[2] = { centre - d, centre + d };
		for (TInt k = 0; k < 2; ++k)
			{
			TInt r = cand[k];
			if (r >= 0 && r < iRows.Count() && iRows[r]->iIconState == TPheRow::ENone && iRows[r]->iIconUrl->Length())
				return r;
			}
		}
	return -1;
	}

void CPheCatalogueView::SetIcon(TInt aRow, CFbsBitmap* aIcon, CFbsBitmap* aMask)
	{
	if (aRow == KPageIcon)
		{
		delete iPageIcon;
		delete iPageMask;
		iPageIcon = aIcon;
		iPageMask = aMask;
		iPageIconState = TPheRow::EReady;
		if (iMode == EDetails && !Moving())
			Redraw();
		return;
		}
	if (aRow < 0 || aRow >= iRows.Count())
		{
		delete aIcon;
		delete aMask;
		return;
		}
	TPheRow* r = iRows[aRow];
	delete r->iIcon;
	delete r->iMask;
	r->iIcon = aIcon;
	r->iMask = aMask;
	r->iIconState = TPheRow::EReady;
	TInt y = iHeaderH + iPad + aRow * iRowH - iOffset;
	if (iMode == EList && y + iRowH > iHeaderH && y < ViewH() && !Moving())
		Redraw();
	}

void CPheCatalogueView::MarkIcon(TInt aRow, TInt aState)
	{
	if (IsShot(aRow))
		MarkShot(aRow, aState);
	else if (aRow == KPageIcon)
		iPageIconState = aState;
	else if (aRow >= 0 && aRow < iRows.Count())
		iRows[aRow]->iIconState = aState;
	}

void CPheCatalogueView::EvictFarIcons()
	{
	if (iRowH <= 0)
		return;
	TInt centre = Max(0, iOffset - iPad + (ViewH() - iHeaderH) / 2) / iRowH;
	for (TInt i = 0; i < iRows.Count(); ++i)
		{
		TPheRow* r = iRows[i];
		if (r->iIcon && Abs(i - centre) > KKeepWindow && !(iMode == EDetails && i == iDetailRow))
			{
			delete r->iIcon;
			delete r->iMask;
			r->iIcon = NULL;
			r->iMask = NULL;
			r->iIconState = TPheRow::ENone;
			}
		}
	}

// ---- drawing primitives

void CPheCatalogueView::Text(const TDesC& aText, const CFont& aFont, TInt aX, TInt aBaseline, TRgb aColour)
	{
	iFrameGc->UseFont(&aFont);
	iFrameGc->SetPenColor(aColour);
	iFrameGc->DrawText(aText, TPoint(aX, aBaseline));
	iFrameGc->DiscardFont();
	}

void CPheCatalogueView::TextClipped(const TDesC& aText, const CFont& aFont, TInt aX, TInt aBaseline, TInt aMaxW, TRgb aColour)
	{
	if (aMaxW <= 0 || aText.Length() == 0)
		return;
	if (aFont.TextWidthInPixels(aText) <= aMaxW)
		{
		Text(aText, aFont, aX, aBaseline, aColour);
		return;
		}
	_LIT(KDots, "...");
	TInt excess = 0;
	TInt n = aFont.TextCount(aText, aMaxW - aFont.TextWidthInPixels(KDots), excess);
	TBuf<160> buf;
	buf.Copy(aText.Left(Min(n, 150)));
	buf.Append(KDots);
	Text(buf, aFont, aX, aBaseline, aColour);
	}

void CPheCatalogueView::FillGradient(const TRect& aRect, TRgb aTop, TRgb aBottom)
	{
	TInt h = aRect.Height();
	iFrameGc->SetPenStyle(CGraphicsContext::ESolidPen);
	iFrameGc->SetPenSize(TSize(1, 1));
	for (TInt y = 0; y < h; ++y)
		{
		iFrameGc->SetPenColor(Lerp(aTop, aBottom, y, h - 1));
		iFrameGc->DrawLine(TPoint(aRect.iTl.iX, aRect.iTl.iY + y), TPoint(aRect.iBr.iX, aRect.iTl.iY + y));
		}
	}

void CPheCatalogueView::DrawSpinner(const TPoint& aCentre, TInt aRadius)
	{
	TInt w = Max(2, aRadius / 6);
	iFrameGc->SetPenStyle(CGraphicsContext::ESolidPen);
	iFrameGc->SetPenSize(TSize(w, w));
	for (TInt k = 0; k < 12; ++k)
		{
		TInt age = (iSpin - k + 12) % 12;
		iFrameGc->SetPenColor(Lerp(KBlue, KDivider, age, 11));
		TInt r0 = aRadius * 55 / 100;
		iFrameGc->DrawLine(TPoint(aCentre.iX + KCos[k] * r0 / 1000, aCentre.iY + KSin[k] * r0 / 1000),
						   TPoint(aCentre.iX + KCos[k] * aRadius / 1000, aCentre.iY + KSin[k] * aRadius / 1000));
		}
	iFrameGc->SetPenSize(TSize(1, 1));
	}

void CPheCatalogueView::DrawButton(const TRect& aRect, const TDesC& aLabel, TBool aEnabled)
	{
	TInt h = aRect.Height();
	TInt r = Sc(9);
	iFrameGc->SetPenStyle(CGraphicsContext::ESolidPen);
	iFrameGc->SetPenSize(TSize(1, 1));
	for (TInt dy = 0; dy < h; ++dy)
		{
		TInt inset = 0;
		TInt d = dy < r ? r - dy : (dy >= h - r ? dy - (h - 1 - r) : 0);
		if (d > 0)
			{
			TReal root;
			Math::Sqrt(root, TReal(r * r - d * d));
			inset = r - TInt(root);
			}
		TRgb c;
		if (aEnabled)
			c = dy < h / 2 ? Lerp(TRgb(0x30, 0x91, 0xe2), TRgb(0x1a, 0x85, 0xde), dy, h / 2)
						   : Lerp(TRgb(0x1a, 0x85, 0xde), KPressed, dy - h / 2, h - h / 2);
		else
			c = TRgb(0xdc, 0xdc, 0xdc);
		iFrameGc->SetPenColor(c);
		iFrameGc->DrawLine(TPoint(aRect.iTl.iX + inset, aRect.iTl.iY + dy), TPoint(aRect.iBr.iX - inset, aRect.iTl.iY + dy));
		}
	TInt tw = iFButton->TextWidthInPixels(aLabel);
	TInt base = aRect.iTl.iY + (h + iFButton->AscentInPixels() - iFButton->DescentInPixels()) / 2;
	Text(aLabel, *iFButton, aRect.iTl.iX + (aRect.Width() - tw) / 2, base, aEnabled ? TRgb(0xf1, 0xf0, 0xf1) : KTextLight);
	}

void CPheCatalogueView::DrawProgress(const TRect& aRect, TInt aPermille)
	{
	iFrameGc->SetPenStyle(CGraphicsContext::ENullPen);
	iFrameGc->SetBrushStyle(CGraphicsContext::ESolidBrush);
	iFrameGc->SetBrushColor(KDivider);
	iFrameGc->DrawRoundRect(aRect, TSize(aRect.Height() / 2, aRect.Height() / 2));
	if (aPermille == KProgressBusy)                 // no percentage (an install, a download of unknown size): a third of
		{                                           // the track sweeps across it
		TInt seg = aRect.Width() / 3;
		TInt span = aRect.Width() + seg;
		TInt x0 = aRect.iTl.iX - seg + span * iBusyPhase / 1000;
		TRect r(Max(x0, aRect.iTl.iX), aRect.iTl.iY, Min(x0 + seg, aRect.iBr.iX), aRect.iBr.iY);
		if (r.Width() > aRect.Height() / 2)
			{
			iFrameGc->SetBrushColor(KBlue);
			iFrameGc->DrawRoundRect(r, TSize(aRect.Height() / 2, aRect.Height() / 2));
			}
		iFrameGc->SetBrushStyle(CGraphicsContext::ENullBrush);
		iFrameGc->SetPenStyle(CGraphicsContext::ESolidPen);
		return;
		}
	TInt w = aRect.Width() * Min(Max(aPermille, 0), 1000) / 1000;
	if (w > aRect.Height())
		{
		iFrameGc->SetBrushColor(KBlue);
		iFrameGc->DrawRoundRect(TRect(aRect.iTl, TSize(w, aRect.Height())), TSize(aRect.Height() / 2, aRect.Height() / 2));
		}
	iFrameGc->SetBrushStyle(CGraphicsContext::ENullBrush);
	iFrameGc->SetPenStyle(CGraphicsContext::ESolidPen);
	}

// ---- the frame

void CPheCatalogueView::Render()
	{
	if (!iFrame || !iFrameGc || !iFTitle)
		return;
	iFrameGc->Reset();
	iFrameGc->SetBrushStyle(CGraphicsContext::ESolidBrush);
	iFrameGc->SetBrushColor(KPage);
	iFrameGc->SetPenStyle(CGraphicsContext::ESolidPen);
	iFrameGc->Clear();
	iFrameGc->SetBrushStyle(CGraphicsContext::ENullBrush);
	const TBool picture = iMode == EDetails && iShotOpen >= 0 && iShotOpen < iShots.Count();
	if (picture)
		RenderShot();
	else if (iMode == EDetails)
		RenderDetails();
	else if (iMode == ESources)
		RenderSources();
	else
		RenderList();
	if (!picture)
		DrawBar();
	if (iShownGc)
		iShownGc->BitBlt(TPoint(0, 0), iFrame);		// only finished frames reach the screen (iShown)
	}

void CPheCatalogueView::DrawHeader(const TDesC& aTitle)
	{
	TInt w = Rect().Width();
	FillGradient(TRect(0, 0, w, iHeaderH - 1), TRgb(0xed, 0xed, 0xed), TRgb(0xe7, 0xe7, 0xe7));
	iFrameGc->SetPenColor(TRgb(0xcf, 0xcf, 0xcf));
	iFrameGc->DrawLine(TPoint(0, 0), TPoint(w, 0));
	TInt rightReserve = iMargin;
	if (iMode == EList)
		{
		if (iTab == 0 && iLoad == ELoading && iRows.Count() > 0)
			{
			DrawSpinner(TPoint(w - iMargin - Sc(12), iHeaderH / 2), Sc(11));
			rightReserve = iMargin + Sc(34);
			}
		else if (iLoad == EReady && iRows.Count() > 0 && iRows[0]->iState != TPheRow::EPlain)
			{
			TBuf<24> n;
			n.Format(_L("%d"), iRows.Count());
			TInt tw = iFInfo->TextWidthInPixels(n);
			Text(n, *iFInfo, w - iMargin - tw, iHeaderH / 2 + iAscInfo / 2, KText2);
			rightReserve = iMargin + tw + Sc(8);
			}
		}
	TextClipped(aTitle, *iFHeader, iMargin, Sc(17) + iAscHeader, w - iMargin - rightReserve, KText);
	}

void CPheCatalogueView::DrawRow(TInt aRow, TInt aY, TBool aPressed)
	{
	const TPheRow& row = *iRows[aRow];
	TInt w = Rect().Width();
	TRgb tc = aPressed ? KWhite : KText;
	TRgb sc = aPressed ? KWhite : KText2;
	if (aPressed)
		{
		iFrameGc->SetBrushStyle(CGraphicsContext::ESolidBrush);
		iFrameGc->SetBrushColor(KPressed);
		iFrameGc->SetPenStyle(CGraphicsContext::ENullPen);
		iFrameGc->DrawRect(TRect(0, aY, w, aY + iRowH));
		iFrameGc->SetBrushStyle(CGraphicsContext::ENullBrush);
		iFrameGc->SetPenStyle(CGraphicsContext::ESolidPen);
		}
	if (row.iState == TPheRow::EPlain)
		{
		// a group row (a category): the name, how many, a chevron
		TInt mid = aY + iRowH / 2;
		TInt cx = w - iMargin - Sc(8);
		iFrameGc->SetPenColor(aPressed ? KWhite : KText2);
		iFrameGc->SetPenSize(TSize(Max(2, Sc(2)), Max(2, Sc(2))));
		iFrameGc->DrawLine(TPoint(cx - Sc(5), mid - Sc(9)), TPoint(cx + Sc(3), mid));
		iFrameGc->DrawLine(TPoint(cx + Sc(3), mid), TPoint(cx - Sc(5), mid + Sc(9)));
		iFrameGc->SetPenSize(TSize(1, 1));
		TInt rxp = cx - Sc(20);
		TInt top = aY + Sc(14);
		TInt lx = iMargin;
		if (row.iIconUrl->Length())                   // a category with its icon
			{
			TPoint ip(Sc(8), aY + (iRowH - iIconPx) / 2);
			if (row.iIcon && row.iIcon->Handle())
				{
				if (row.iMask)
					iFrameGc->BitBltMasked(ip, row.iIcon, TRect(row.iIcon->SizeInPixels()), row.iMask, EFalse);
				else
					iFrameGc->BitBlt(ip, row.iIcon);
				}
			lx = Sc(8) + iIconPx + Sc(16);
			}
		TextClipped(*row.iName, *iFTitle, lx, top + iAscTitle, rxp - lx, tc);
		TextClipped(*row.iInfo, *iFInfo, lx, top + iFTitle->HeightInPixels() + Sc(2) + iAscInfo, rxp - lx, sc);
		return;
		}
	// icon (or its placeholder)
	TPoint ip(Sc(8), aY + (iRowH - iIconPx) / 2);
	if (row.iIcon && row.iIcon->Handle())
		{
		if (row.iMask)
			iFrameGc->BitBltMasked(ip, row.iIcon, TRect(row.iIcon->SizeInPixels()), row.iMask, EFalse);
		else
			iFrameGc->BitBlt(ip, row.iIcon);
		}
	else
		{
		iFrameGc->SetBrushStyle(CGraphicsContext::ESolidBrush);
		iFrameGc->SetBrushColor(aPressed ? TRgb(0x5a, 0xa9, 0xec) : TRgb(0xe2, 0xe2, 0xe2));
		iFrameGc->SetPenStyle(CGraphicsContext::ENullPen);
		iFrameGc->DrawRoundRect(TRect(ip, TSize(iIconPx, iIconPx)), TSize(Sc(10), Sc(10)));
		iFrameGc->SetBrushStyle(CGraphicsContext::ENullBrush);
		iFrameGc->SetPenStyle(CGraphicsContext::ESolidPen);
		}
	TInt tx = Sc(8) + iIconPx + Sc(16);
	TInt rx = w - Sc(14);
	TInt titleTop = aY + Sc(6);
	TextClipped(*row.iName, *iFTitle, tx, titleTop + iAscTitle, rx - tx, tc);
	// the state slot, right-aligned on the info line
	TPtrC state;
	TRgb stateColour = aPressed ? KWhite : KBlue;
	_LIT(KFree, "Free");
	_LIT(KInstalled, "Installed");
	_LIT(KUpdate, "Update");
	switch (row.iState)
		{
	case TPheRow::EInstalled: state.Set(KInstalled); break;
	case TPheRow::EUpdate: state.Set(KUpdate); if (!aPressed) stateColour = KRed; break;
	default: state.Set(KFree); break;
		}
	TInt infoTop = titleTop + iFTitle->HeightInPixels() + Sc(1);
	TInt stateW = iFInfo->TextWidthInPixels(state);
	Text(state, *iFInfo, rx - stateW, infoTop + iAscInfo, stateColour);
	TextClipped(*row.iInfo, *iFInfo, tx, infoTop + iAscInfo, rx - stateW - Sc(10) - tx, sc);
	if (row.iTag->Length())
		Text(*row.iTag, *iFSmall, tx, aY + iRowH - Sc(9) - (iFSmall->HeightInPixels() - iAscSmall), aPressed ? KWhite : KTextLight);
	}

static const TRgb KBarTop(0x42, 0x42, 0x42);
static const TRgb KBarBottom(0x1c, 0x1c, 0x1c);
static const TRgb KBarIcon(0xd2, 0xd2, 0xd2);
static const TRgb KBarActive(0x7c, 0xc2, 0xff);
enum { EIconBack, EIconExit, EIconHome, EIconCategories, EIconSearch, EIconMyApps, EIconUpdates, EIconOptions };
static const TInt KBarCells = 7;                    // back/exit, the five tabs, options
static const TInt KOptionsCell = KBarCells - 1;
static const TInt KUpdatesTab = 4;

TInt CPheCatalogueView::BarCell(const TPoint& aPos) const
	{
	TInt w = Rect().Width();
	if (aPos.iY < ViewH() || aPos.iY >= Rect().Height() || aPos.iX < 0 || aPos.iX >= w)
		return -1;
	return Min(KOptionsCell, aPos.iX * KBarCells / w);
	}

void CPheCatalogueView::SetTab(TInt aTab)
	{
	iFling = EFalse;
	iTab = aTab;
	iSelShown = EFalse;
	iUi.UiTab(aTab);                                // (the application fills the rows for it)
	Redraw();
	if (aTab == 0)
		iUi.UiIconWanted();
	}

void CPheCatalogueView::SelectTab(TInt aTab)
	{
	iTab = aTab;
	iSelShown = EFalse;
	Redraw();
	}

void CPheCatalogueView::SetPage(const TDesC& aTitle, const TDesC& aEmpty)
	{
	HBufC* t = aTitle.Alloc();
	HBufC* e = aEmpty.Alloc();
	delete iPageTitle;
	iPageTitle = t;
	delete iPageEmpty;
	iPageEmpty = e;
	// a new page (a category, a search, My apps): scroll to its top and repaint the whole view, header included, now --
	// the rows of the page it replaces are gone with their offset, and the next frame is the first of the new page
	ResetScroll();
	iListOffset = 0;
	Redraw();
	}

void CPheCatalogueView::BarAction(TInt aCell)
	{
	if (aCell == 0)                                 // back on a details page / a tab, exit on the root
		{
		if (iMode != EList)
			iUi.UiBack();
		else if (!AtRoot())
			iUi.UiTabBack();                        // a category, a search, another tab: back to Home
		else
			iUi.UiExit();
		return;
		}
	if (aCell == KOptionsCell)                      // the options menu
		{
		iUi.UiOptions();
		return;
		}
	if (iMode != EList)
		iUi.UiBack();
	if (iTab == aCell - 1 && iTab == 0)
		{
		ScrollTo(0);
		Redraw();
		}
	else if (iTab == aCell - 1)
		iUi.UiTab(iTab);                            // the same tab again: its start (the categories, a new search)
	else
		SetTab(aCell - 1);
	}

void CPheCatalogueView::DrawBarIcon(TInt aKind, const TPoint& aC, TRgb aColour)
	{
	TInt h = Sc(12);                                // half the glyph box
	TInt pw = Max(2, Sc(3));
	CFbsBitGc& gc = *iFrameGc;
	gc.SetPenStyle(CGraphicsContext::ESolidPen);
	gc.SetPenColor(aColour);
	gc.SetPenSize(TSize(pw, pw));
	gc.SetBrushStyle(CGraphicsContext::ENullBrush);
	TInt x = aC.iX, y = aC.iY;
	switch (aKind)
		{
	case EIconBack:
		{
		TInt q = h * 7 / 10;
		gc.DrawLine(TPoint(x - h, y), TPoint(x + h, y));
		gc.DrawLine(TPoint(x - h, y), TPoint(x - h + q, y - q));
		gc.DrawLine(TPoint(x - h, y), TPoint(x - h + q, y + q));
		break;
		}
	case EIconExit:
		{
		TInt q = h * 8 / 10;
		gc.DrawLine(TPoint(x - q, y - q), TPoint(x + q, y + q));
		gc.DrawLine(TPoint(x - q, y + q), TPoint(x + q, y - q));
		break;
		}
	case EIconHome:
		{
		TInt hw = h * 7 / 10;
		gc.DrawLine(TPoint(x - h - pw / 2, y), TPoint(x, y - h));
		gc.DrawLine(TPoint(x, y - h), TPoint(x + h + pw / 2, y));
		gc.DrawLine(TPoint(x - hw, y), TPoint(x - hw, y + h));
		gc.DrawLine(TPoint(x + hw, y), TPoint(x + hw, y + h));
		gc.DrawLine(TPoint(x - hw, y + h), TPoint(x + hw + 1, y + h));
		break;
		}
	case EIconCategories:
		{
		gc.SetPenStyle(CGraphicsContext::ENullPen);
		gc.SetBrushStyle(CGraphicsContext::ESolidBrush);
		gc.SetBrushColor(aColour);
		TInt s = h - Sc(2);
		TInt gap = Sc(4);
		for (TInt i = 0; i < 4; ++i)
			{
			TInt cx = x + ((i & 1) ? gap / 2 : -gap / 2 - s);
			TInt cy = y + ((i & 2) ? gap / 2 : -gap / 2 - s);
			gc.DrawRoundRect(TRect(TPoint(cx, cy), TSize(s, s)), TSize(Sc(2), Sc(2)));
			}
		break;
		}
	case EIconSearch:
		{
		TInt r = h * 7 / 10;
		TInt cx = x - h / 5, cy = y - h / 5;
		gc.DrawEllipse(TRect(cx - r, cy - r, cx + r, cy + r));
		gc.DrawLine(TPoint(cx + r * 7 / 10, cy + r * 7 / 10), TPoint(x + h, y + h));
		break;
		}
	case EIconOptions:
		{
		gc.SetPenStyle(CGraphicsContext::ENullPen);
		gc.SetBrushStyle(CGraphicsContext::ESolidBrush);
		gc.SetBrushColor(aColour);
		TInt d = Max(3, Sc(5));
		for (TInt i = -1; i <= 1; ++i)
			gc.DrawRect(TRect(TPoint(x - d / 2, y + i * h * 7 / 10 - d / 2), TSize(d, d)));
		break;
		}
	case EIconUpdates:
		{
		TInt q = h * 6 / 10;
		gc.DrawLine(TPoint(x, y - h), TPoint(x, y + h / 3));
		gc.DrawLine(TPoint(x, y + h / 3), TPoint(x - q, y + h / 3 - q));
		gc.DrawLine(TPoint(x, y + h / 3), TPoint(x + q, y + h / 3 - q));
		gc.DrawLine(TPoint(x - h, y + h / 3), TPoint(x - h, y + h));
		gc.DrawLine(TPoint(x - h, y + h), TPoint(x + h, y + h));
		gc.DrawLine(TPoint(x + h, y + h), TPoint(x + h, y + h / 3));
		break;
		}
	case EIconMyApps:
		{
		TInt step = h * 7 / 10;
		for (TInt i = -1; i <= 1; ++i)
			{
			TInt ly = y + i * step;
			gc.DrawLine(TPoint(x - h, ly), TPoint(x - h + pw, ly));
			gc.DrawLine(TPoint(x - h / 3, ly), TPoint(x + h, ly));
			}
		break;
		}
		}
	gc.SetPenSize(TSize(1, 1));
	gc.SetPenStyle(CGraphicsContext::ESolidPen);
	gc.SetBrushStyle(CGraphicsContext::ENullBrush);
	}

// the bottom toolbar: back/exit at the left, then the four tabs (the selected one lit, the pressed one blue)
void CPheCatalogueView::DrawBar()
	{
	TInt w = Rect().Width();
	TInt top = ViewH();
	TInt bottom = Rect().Height();
	FillGradient(TRect(0, top, w, bottom), KBarTop, KBarBottom);
	iFrameGc->SetPenColor(TRgb(0x0c, 0x0c, 0x0c));
	iFrameGc->DrawLine(TPoint(0, top), TPoint(w, top));
	for (TInt i = 0; i < KBarCells; ++i)
		{
		TInt x0 = i * w / KBarCells, x1 = (i + 1) * w / KBarCells;
		TRect cell(x0, top + 2, x1, bottom);
		TBool pressed = (iBarDown == i);
		TBool active = (i > 0 && i < KOptionsCell && i - 1 == iTab && iMode == EList);
		if (pressed)
			FillGradient(cell, TRgb(0x30, 0x91, 0xe2), TRgb(0x1a, 0x85, 0xde));
		else if (active)
			{
			FillGradient(cell, TRgb(0x34, 0x34, 0x34), TRgb(0x12, 0x12, 0x12));
			iFrameGc->SetPenColor(KBlue);
			iFrameGc->SetPenSize(TSize(1, Sc(3)));
			iFrameGc->DrawLine(TPoint(x0, top + 3), TPoint(x1, top + 3));
			iFrameGc->SetPenSize(TSize(1, 1));
			}
		TInt kind = i == 0 ? (AtRoot() ? EIconExit : EIconBack) : (i == KOptionsCell ? EIconOptions : EIconHome + (i - 1));
		TPoint c((x0 + x1) / 2, top + 2 + (bottom - top - 2) / 2);
		DrawBarIcon(kind, c, pressed ? KWhite : (active ? KBarActive : KBarIcon));
		if (i - 1 == KUpdatesTab && iUpdateCount > 0)
			DrawBadge(TPoint(c.iX + Sc(13), c.iY - Sc(11)), iUpdateCount);
		}
	// dividers: back/exit | tabs | options
	iFrameGc->SetPenColor(TRgb(0x0c, 0x0c, 0x0c));
	iFrameGc->DrawLine(TPoint(w / KBarCells, top + 4), TPoint(w / KBarCells, bottom));
	iFrameGc->DrawLine(TPoint(KOptionsCell * w / KBarCells, top + 4), TPoint(KOptionsCell * w / KBarCells, bottom));
	}

void CPheCatalogueView::DrawEmpty(const TDesC& aMessage, TBool aError, TBool aButton)
	{
	TInt w = Rect().Width();
	TInt cy = iHeaderH + (ViewH() - iHeaderH) / 2;
	TInt y = cy - Sc(40);
	TInt tw = iFTitle->TextWidthInPixels(aMessage);
	if (tw > w - 2 * iMargin)
		tw = w - 2 * iMargin;
	TextClipped(aMessage, *iFTitle, (w - tw) / 2, y + iAscTitle, w - 2 * iMargin, aError ? KRed : KText2);
	if (aButton)
		{
		TInt bw = Sc(160);
		iRetryRect = TRect(TPoint((w - bw) / 2, y + Sc(50)), TSize(bw, Sc(48)));
		_LIT(KRetry, "Try again");
		DrawButton(iRetryRect, KRetry, ETrue);
		}
	}

void CPheCatalogueView::RenderList()
	{
	TInt w = Rect().Width();
	TInt h = ViewH();
	TInt n = iRows.Count();
	iRetryRect = TRect();
	if (n > 0)
		{
		TInt first = Max(0, (iOffset - iPad) / iRowH);
		TInt last = Min(n - 1, Max(0, iOffset + h - iHeaderH - iPad) / iRowH);
		for (TInt i = first; i <= last; ++i)
			{
			TInt y = iHeaderH + iPad + i * iRowH - iOffset;
			TBool pressed = (iDown && iShowPressed && !iDragging && i == iPressRow) || iFlash && i == iPressRow || (iSelShown && i == iSel);
			DrawRow(i, y, pressed);
			if (i != n - 1 && !pressed)
				{
				iFrameGc->SetPenColor(KDivider);
				iFrameGc->DrawLine(TPoint(0, y + iRowH - 1), TPoint(w, y + iRowH - 1));
				}
			}
		}
	else if (iLoad == ELoading)
		{
		TInt cy = iHeaderH + (h - iHeaderH) / 2;
		DrawSpinner(TPoint(w / 2, cy - Sc(10)), Sc(24));
		if (iLoadMsg && iLoadMsg->Length())
			{
			TInt tw = iFInfo->TextWidthInPixels(*iLoadMsg);
			TextClipped(*iLoadMsg, *iFInfo, Max(iMargin, (w - tw) / 2), cy + Sc(48) + iAscInfo, w - 2 * iMargin, KText2);
			}
		}
	else if (iLoad == EFailed)
		{
		_LIT(KMsg, "Cannot load the catalogue");
		DrawEmpty(iLoadMsg && iLoadMsg->Length() ? *iLoadMsg : static_cast<const TDesC&>(KMsg), ETrue, ETrue);
		}
	else
		{
		_LIT(KNone, "No apps for this device");
		DrawEmpty(iPageEmpty && iPageEmpty->Length() ? *iPageEmpty : static_cast<const TDesC&>(KNone), EFalse, EFalse);
		}
	if (iHome && iPad > 0)
		{
		TInt top = -Min(iOffset, iPad);
		DrawBanner(top);                            // scrolls away up to a header-high strip; the banner is Home's title
		if (iLoad == ELoading && iRows.Count() > 0) // a refresh over cached rows: the spinner on the strip that stays
			DrawSpinner(TPoint(iMargin + Sc(12), top + iPad + iHeaderH / 2), Sc(11));
		return;
		}
	_LIT(KTitle, "Catalogue");
	DrawHeader(iPageTitle && iPageTitle->Length() ? *iPageTitle : static_cast<const TDesC&>(KTitle));
	}

// ---- the Sources page: the Phorepoc index with its switch, one row per added source (Remove), "Add source"

void CPheCatalogueView::DrawSwitch(const TRect& aRect, TBool aOn, TBool aEnabled, TBool aPressed)
	{
	TRgb track = aPressed ? KWhite : (aOn ? (aEnabled ? KBlue : TRgb(0xa9, 0xc7, 0xe6)) : (aEnabled ? TRgb(0xb4, 0xb4, 0xb4) : TRgb(0xd8, 0xd8, 0xd8)));
	TRgb knob = aPressed ? KPressed : KWhite;
	iFrameGc->SetBrushStyle(CGraphicsContext::ESolidBrush);
	iFrameGc->SetPenStyle(CGraphicsContext::ENullPen);
	iFrameGc->SetBrushColor(track);
	iFrameGc->DrawRoundRect(aRect, TSize(aRect.Height() / 2, aRect.Height() / 2));
	TInt d = aRect.Height() - Sc(6);
	TInt kx = aOn ? aRect.iBr.iX - Sc(3) - d : aRect.iTl.iX + Sc(3);
	iFrameGc->SetBrushColor(knob);
	iFrameGc->DrawEllipse(TRect(TPoint(kx, aRect.iTl.iY + Sc(3)), TSize(d, d)));
	iFrameGc->SetBrushStyle(CGraphicsContext::ENullBrush);
	iFrameGc->SetPenStyle(CGraphicsContext::ESolidPen);
	}

void CPheCatalogueView::DrawSourceRow(TInt aRow, TInt aY, TBool aPressed)
	{
	const TPheSrc& s = *iSrc[aRow];
	TInt w = Rect().Width();
	TRect zone(w - iSrcZoneW, aY, w, aY + iSrcRowH);
	if (aPressed)
		{
		iFrameGc->SetBrushStyle(CGraphicsContext::ESolidBrush);
		iFrameGc->SetBrushColor(KPressed);
		iFrameGc->SetPenStyle(CGraphicsContext::ENullPen);
		iFrameGc->DrawRect(s.iKind == TPheSrc::EUser ? zone : TRect(0, aY, w, aY + iSrcRowH));
		iFrameGc->SetBrushStyle(CGraphicsContext::ENullBrush);
		iFrameGc->SetPenStyle(CGraphicsContext::ESolidPen);
		}
	TBool all = aPressed && s.iKind != TPheSrc::EUser;       // (an added source's row only lights its Remove zone)
	TRgb tc = all ? KWhite : KText;
	TRgb sc = all ? KWhite : KText2;
	TInt rx = w - iMargin;
	if (s.iKind == TPheSrc::EDefault)
		rx -= Sc(52) + Sc(12);
	else if (s.iKind == TPheSrc::EUser)
		rx = zone.iTl.iX - Sc(10);
	else
		rx -= Sc(24);
	TInt titleTop = aY + Sc(9);
	TextClipped(*s.iTitle, *iFTitle, iMargin, titleTop + iAscTitle, rx - iMargin, tc);
	TInt infoTop = titleTop + iFTitle->HeightInPixels() + Sc(2);
	TextClipped(*s.iInfo, *iFInfo, iMargin, infoTop + iAscInfo, rx - iMargin, sc);
	switch (s.iKind)
		{
	case TPheSrc::EDefault:
		{
		TInt sw = Sc(52), sh = Sc(28);
		DrawSwitch(TRect(TPoint(w - iMargin - sw, aY + (iSrcRowH - sh) / 2), TSize(sw, sh)), s.iOn, s.iEnabled, all);
		break;
		}
	case TPheSrc::EUser:
		{
		_LIT(KRemove, "Remove");
		TInt tw = iFInfo->TextWidthInPixels(KRemove);
		iFrameGc->SetPenColor(aPressed ? KWhite : KDivider);
		iFrameGc->DrawLine(TPoint(zone.iTl.iX, aY + Sc(10)), TPoint(zone.iTl.iX, aY + iSrcRowH - Sc(10)));
		Text(KRemove, *iFInfo, zone.iTl.iX + (zone.Width() - tw) / 2, aY + (iSrcRowH + iAscInfo) / 2 - Sc(2), aPressed ? KWhite : KRed);
		break;
		}
	default:
		{
		// the chevron of a pivot row
		TInt cx = w - iMargin - Sc(6), cy = aY + iSrcRowH / 2, ch = Sc(8);
		iFrameGc->SetPenColor(all ? KWhite : KText2);
		iFrameGc->SetPenSize(TSize(Max(1, Sc(2)), Max(1, Sc(2))));
		iFrameGc->DrawLine(TPoint(cx - Sc(5), cy - ch), TPoint(cx + Sc(2), cy));
		iFrameGc->DrawLine(TPoint(cx + Sc(2), cy), TPoint(cx - Sc(5), cy + ch));
		iFrameGc->SetPenSize(TSize(1, 1));
		break;
		}
		}
	}

void CPheCatalogueView::RenderSources()
	{
	TInt w = Rect().Width();
	TInt h = ViewH();
	TInt n = iSrc.Count();
	iRetryRect = TRect();
	TInt first = Max(0, iOffset / iSrcRowH);
	TInt last = Min(n - 1, (iOffset + h - iHeaderH) / iSrcRowH);
	for (TInt i = first; i <= last; ++i)
		{
		TInt y = iHeaderH + i * iSrcRowH - iOffset;
		TBool touch = (iDown && iShowPressed && !iDragging && i == iPressRow) || (iFlash && i == iPressRow);
		if (touch && iSrc[i]->iKind == TPheSrc::EUser && !InRemoveZone(iDownPos.iX))
			touch = EFalse;
		TBool pressed = touch || (iSelShown && i == iSel);
		DrawSourceRow(i, y, pressed);
		if (i != n - 1 && !pressed)
			{
			iFrameGc->SetPenColor(KDivider);
			iFrameGc->DrawLine(TPoint(0, y + iSrcRowH - 1), TPoint(w, y + iSrcRowH - 1));
			}
		}
	if (iSrcStatus)
		{
		TInt y = iHeaderH + n * iSrcRowH - iOffset + Sc(10);
		if (y + iFInfo->HeightInPixels() > iHeaderH && y < h)
			TextClipped(*iSrcStatus, *iFInfo, iMargin, y + iAscInfo, w - 2 * iMargin, iSrcStatusError ? KRed : KText2);
		}
	_LIT(KTitle, "Sources");
	DrawHeader(iSrcTitle ? *iSrcTitle : static_cast<const TDesC&>(KTitle));
	}

// A tap (aX = its x) or the Enter key (aX < 0) on a row of the Sources page. The application may rebuild the rows.
void CPheCatalogueView::SourceAction(TInt aRow, TInt aX)
	{
	if (aRow < 0 || aRow >= iSrc.Count())
		return;
	switch (iSrc[aRow]->iKind)
		{
	case TPheSrc::EDefault:
		iUi.UiSourceToggleDefault();
		break;
	case TPheSrc::EUser:
		if (aX < 0 || InRemoveZone(aX))
			iUi.UiSourceRemove(aRow - 1);              // (row 0 is the default index)
		break;
	case TPheSrc::EVersion:
		iUi.UiVersion(aRow);
		break;
	default:
		iUi.UiSourceAdd();
		break;
		}
	}

void CPheCatalogueView::RenderDetails()
	{
	TInt w = Rect().Width();
	TInt h = ViewH();
	TInt y = iHeaderH - iOffset;
	// item header block: icon + meta lines
	TInt icon = Sc(96);
	TInt ix = iMargin, iy = y + Sc(8);
	if (iPageIcon)
		{
		if (iPageMask)
			iFrameGc->BitBltMasked(TPoint(ix, iy), iPageIcon, TRect(iPageIcon->SizeInPixels()), iPageMask, EFalse);
		else
			iFrameGc->BitBlt(TPoint(ix, iy), iPageIcon);
		}
	else if (iDetailRow >= 0 && iDetailRow < iRows.Count() && iRows[iDetailRow]->iIcon)   // the list's, until its own is there
		{
		TPheRow& r = *iRows[iDetailRow];
		TRect dest(TPoint(ix, iy), TSize(icon, icon));
		if (r.iMask)
			iFrameGc->DrawBitmapMasked(dest, r.iIcon, TRect(r.iIcon->SizeInPixels()), r.iMask, EFalse);
		else
			iFrameGc->DrawBitmap(dest, r.iIcon);
		}
	else
		{
		iFrameGc->SetBrushStyle(CGraphicsContext::ESolidBrush);
		iFrameGc->SetBrushColor(TRgb(0xe2, 0xe2, 0xe2));
		iFrameGc->SetPenStyle(CGraphicsContext::ENullPen);
		iFrameGc->DrawRoundRect(TRect(TPoint(ix, iy), TSize(icon, icon)), TSize(Sc(14), Sc(14)));
		iFrameGc->SetBrushStyle(CGraphicsContext::ENullBrush);
		iFrameGc->SetPenStyle(CGraphicsContext::ESolidPen);
		}
	TInt tx = ix + icon + Sc(16);
	if (iDMeta)
		{
		TInt ly = y + Sc(16);
		TInt pos = 0;
		for (TInt line = 0; line < 4 && pos < iDMeta->Length(); ++line)
			{
			TPtrC rest = iDMeta->Mid(pos);
			TInt nl = rest.Locate('\n');
			TPtrC one = nl >= 0 ? rest.Left(nl) : rest;
			TextClipped(one, line == 0 ? *iFTitle : *iFInfo, tx, ly + (line == 0 ? iAscTitle : iAscInfo), w - tx - iMargin, line == 0 ? KText : KText2);
			ly += (line == 0 ? iFTitle->HeightInPixels() : iFInfo->HeightInPixels()) + Sc(3);
			pos += (nl >= 0 ? nl + 1 : rest.Length());
			}
		}
	y += Sc(112);
	// status line
	if (iDStatus)
		{
		TextClipped(*iDStatus, *iFInfo, iMargin, y + Sc(4) + iAscInfo, w - 2 * iMargin, iDStatusError ? KRed : KText);
		y += Sc(30);
		}
	// the action button
	TRect btn(TPoint(iMargin, y + Sc(4)), TSize(w - 2 * iMargin, Sc(48)));
	iDButtonRect = btn;
	if (iDButton)
		DrawButton(btn, *iDButton, iDButtonOn);
	y += Sc(60);
	iDOpenRect = iDRemoveRect = TRect();
	if (iDOpen || iDRemove)
		{
		TInt bh = Sc(48);
		TInt right = w - iMargin;
		if (iDRemove)
			{
			iDRemoveRect = TRect(TPoint(right - bh, y), TSize(bh, bh));
			DrawBin(iDRemoveRect, iDExtraDown == 2);
			right -= bh + Sc(10);
			}
		if (iDOpen)
			{
			iDOpenRect = TRect(TPoint(iMargin, y), TPoint(right, y + bh));
			DrawButton(iDOpenRect, _L("Open"), iDExtraDown != 1);
			}
		y += bh + Sc(12);
		}
	if (iDProgress >= 0 || iDProgress == KProgressBusy)
		{
		DrawProgress(TRect(TPoint(iMargin, y + Sc(2)), TSize(w - 2 * iMargin, Sc(8))), iDProgress);
		y += Sc(22);
		}
	iFrameGc->SetPenColor(KDivider);
	iFrameGc->DrawLine(TPoint(0, y), TPoint(w, y));
	y += Sc(12);
	DrawShots(y);
	// the description: wrapped, only the visible lines are drawn
	if (iDBody)
		{
		TInt lineH = iFInfo->HeightInPixels() + Sc(4);
		TInt width = w - 2 * iMargin;
		TInt pos = 0;
		TInt len = iDBody->Length();
		while (pos < len)
			{
			TPtrC rest = iDBody->Mid(pos);
			TInt nl = rest.Locate('\n');
			TInt excess = 0;
			TInt fit = iFInfo->TextCount(rest, width, excess);
			if (fit < 1)
				fit = 1;
			TInt take = fit;
			TInt skip = 0;
			if (nl >= 0 && nl <= fit)
				{
				take = nl;
				skip = 1;
				}
			else if (fit < rest.Length())
				{
				TInt sp = rest.Left(fit).LocateReverse(' ');
				if (sp > 0)
					{
					take = sp;
					skip = 1;
					}
				}
			if (y + lineH > iHeaderH && y < h)
				Text(rest.Left(take), *iFInfo, iMargin, y + iAscInfo, KText);
			y += lineH;
			pos += take + skip;
			}
		}
	y += Sc(16);
	iDContentH = y + iOffset - iHeaderH;
	iFrameGc->SetBrushStyle(CGraphicsContext::ENullBrush);
	TPtrC title = iDTitle ? TPtrC(*iDTitle) : TPtrC();
	DrawHeader(title);
	}

void CPheCatalogueView::Draw(const TRect& aRect) const
	{
	CWindowGc& gc = SystemGc();
	if (iShown)
		{
		gc.BitBlt(TPoint(0, 0), iShown, aRect);
		if (!iPainted)
			{
			const_cast<CPheCatalogueView*>(this)->iPainted = ETrue;
			iUi.UiFirstPaint();
			}
		}
	else
		{
		gc.SetBrushStyle(CGraphicsContext::ESolidBrush);
		gc.SetBrushColor(KPage);
		gc.Clear(aRect);
		}
	}

// ---- motion

TInt CPheCatalogueView::NowMs() const
	{
	TTime t;
	t.UniversalTime();
	return TInt((t.Int64() / 1000) & 0x3fffffff);
	}

void CPheCatalogueView::StartTicking()
	{
	if (!iTimer->IsActive())
		{
		iLastTick = NowMs();
		iTimer->Start(KTickUs, KTickUs, TCallBack(TickCb, this));
		}
	}

TInt CPheCatalogueView::TickCb(TAny* aSelf)
	{
	static_cast<CPheCatalogueView*>(aSelf)->Tick();
	return 0;
	}

void CPheCatalogueView::Tick()
	{
	TInt now = NowMs();
	TInt dt = now - iLastTick;
	if (dt < 1)
		dt = 1;
	if (dt > 100)
		dt = 100;
	iLastTick = now;
	TBool dirty = EFalse;
	TBool keep = EFalse;
	if (iFling)
		{
		TReal dts = TReal(dt) / 1000.0;
		TReal v = iVelocity;
		TReal decel = TReal(Sc(500)) * dts;
		v = v * (1.0 - 2.4 * dts);
		if (v > 0)
			v = (v > decel) ? v - decel : 0;
		else
			v = (v < -decel) ? v + decel : 0;
		iVelocity = v;
		iOffsetF += v * dts;
		TInt max = MaxOffset();
		if (iOffsetF < 0 || iOffsetF > max)
			{
			iOffsetF = iOffsetF < 0 ? 0 : max;
			iFling = EFalse;
			}
		if (v > -TReal(Sc(30)) && v < TReal(Sc(30)))
			iFling = EFalse;
		TInt o = TInt(iOffsetF);
		if (o != iOffset)
			{
			iOffset = o;
			dirty = ETrue;
			}
		if (!iFling)
			{
			dirty = ETrue;
			iUi.UiIconWanted();
			}
		else
			keep = ETrue;
		}
	if (iDown)
		{
		keep = ETrue;
		if (!iDragging && !iShowPressed && iPressRow >= 0 && now - iDownTime >= KPressDelayMs)
			{
			iShowPressed = ETrue;
			dirty = ETrue;
			}
		}
	if (!iDown && TickShots(dt))
		{
		dirty = ETrue;
		keep = ETrue;
		}
	if (iFlash && now >= iFlashUntil)
		{
		iFlash = EFalse;
		dirty = ETrue;
		}
	if (iFlash)
		keep = ETrue;
	if (iMode == EDetails && iDProgress == KProgressBusy)
		{
		keep = ETrue;
		iBusyPhase = (iBusyPhase + dt * 1000 / 1400) % 1000;   // one sweep in 1.4 s
		dirty = ETrue;
		}
	if (iLoad == ELoading)
		{
		keep = ETrue;
		iSpinAcc += dt;
		if (iSpinAcc >= 80)
			{
			iSpinAcc = 0;
			iSpin = (iSpin + 1) % 12;
			dirty = ETrue;
			}
		}
	if (dirty)
		Redraw();
	if (!keep)
		iTimer->Cancel();
	}

void CPheCatalogueView::PointerDown(const TPoint& aPos)
	{
	if (BarCell(aPos) >= 0)
		{
		iFling = EFalse;
		iDown = EFalse;
		iBarDown = BarCell(aPos);
		Redraw();
		return;
		}
	iBarDown = -1;
	iDown = ETrue;
	iDragging = EFalse;
	iShowPressed = EFalse;
	iCaught = iFling || iShotVel != 0;
	iFling = EFalse;
	iDownPos = aPos;
	iLastPos = aPos;
	iDownTime = NowMs();
	iDownOffset = iOffset;
	iPressRow = RowAt(aPos.iY);
	iSampleCount = 0;
	iSelShown = EFalse;
	iSamples[0][0] = iDownTime;
	iSamples[0][1] = aPos.iY;
	iSampleCount = 1;
	iRetryDown = iRetryRect.Contains(aPos);
	iDButtonDown = (iMode == EDetails && iDButtonOn && iDButtonRect.Contains(aPos));
	iShotVel = 0;
	iShotDrag = EFalse;
	iShotDownX = iShotX;
	iShotSel = -1;
	iShotPress = iMode == EDetails ? ShotAt(aPos) : -1;
	iDExtraDown = 0;
	if (iMode == EDetails && iDOpen && iDOpenRect.Contains(aPos))
		iDExtraDown = 1;
	else if (iMode == EDetails && iDRemove && iDRemoveRect.Contains(aPos))
		iDExtraDown = 2;
	if (iDExtraDown)
		Redraw();
	StartTicking();
	}

void CPheCatalogueView::PointerDrag(const TPoint& aPos)
	{
	if (iBarDown >= 0)
		{
		if (BarCell(aPos) != iBarDown)
			{
			iBarDown = -1;
			Redraw();
			}
		return;
		}
	if (!iDown)
		return;
	TInt dy = aPos.iY - iDownPos.iY;
	TInt dx = aPos.iX - iDownPos.iX;
	if (!iDragging && !iShotDrag && iMode == EDetails && iShotRect.Contains(iDownPos) && Abs(dx) > Sc(10) && Abs(dx) > Abs(dy))
		{
		iShotDrag = ETrue;                          // sideways on the strip: it moves, the page stays
		iShotPress = -1;
		iSampleCount = 0;
		}
	if (!iDragging && !iShotDrag && Abs(dy) > Sc(10))
		{
		iDragging = ETrue;
		iShotPress = -1;
		iShowPressed = EFalse;
		iPressRow = -1;
		iDButtonDown = EFalse;
		iRetryDown = EFalse;
		if (iDExtraDown)
			{
			iDExtraDown = 0;
			Redraw();
			}
		}
	if (iDragging || iShotDrag)
		{
		TInt oldOff = iShotDrag ? iShotX : iOffset;
		if (iShotDrag)
			ScrollShots(iShotDownX - dx);
		else
			ScrollTo(iDownOffset - dy);
		TInt now = NowMs();
		if (iSampleCount == 8)
			{
			for (TInt i = 1; i < 8; ++i)
				{
				iSamples[i - 1][0] = iSamples[i][0];
				iSamples[i - 1][1] = iSamples[i][1];
				}
			--iSampleCount;
			}
		iSamples[iSampleCount][0] = now;
		iSamples[iSampleCount][1] = iShotDrag ? aPos.iX : aPos.iY;
		++iSampleCount;
		if ((iShotDrag ? iShotX : iOffset) != oldOff)
			Redraw();
		}
	iLastPos = aPos;
	}

void CPheCatalogueView::PointerUp(const TPoint& aPos)
	{
	if (iBarDown >= 0)
		{
		TInt cell = iBarDown;
		iBarDown = -1;
		Redraw();
		if (BarCell(aPos) == cell)
			BarAction(cell);
		return;
		}
	if (!iDown)
		return;
	iDown = EFalse;
	const TBool strip = iShotDrag;
	const TInt shot = iShotPress;
	TBool wasDragging = iDragging || strip;
	iDragging = EFalse;
	iShotDrag = EFalse;
	iShotPress = -1;
	if (wasDragging)
		{
		// the speed over the last ~100 ms of the touch
		TInt now = NowMs();
		TInt i = iSampleCount - 1;
		while (i > 0 && now - iSamples[i - 1][0] <= 120)
			--i;
		TInt span = iSamples[iSampleCount - 1][0] - iSamples[i][0];
		TInt dist = iSamples[iSampleCount - 1][1] - iSamples[i][1];
		TBool stale = now - iSamples[iSampleCount - 1][0] > 80;
		if (span > 0 && !stale)
			{
			iVelocity = -TReal(dist) * 1000.0 / TReal(span);
			TReal cap = TReal(Sc(6000));
			if (iVelocity > cap) iVelocity = cap;
			if (iVelocity < -cap) iVelocity = -cap;
			if (iVelocity > TReal(Sc(60)) || iVelocity < -TReal(Sc(60)))
				{
				if (strip)
					{
					iShotVel = iVelocity;
					iShotXF = iShotX;
					}
				else
					iFling = ETrue;
				iOffsetF = iOffset;
				StartTicking();
				return;
				}
			}
		Redraw();
		iUi.UiIconWanted();
		return;
		}
	TBool caught = iCaught;
	iCaught = EFalse;
	TInt row = RowAt(aPos.iY);
	if (iMode == EList)
		{
		if (iRetryDown && iRetryRect.Contains(aPos))
			{
			iRetryDown = EFalse;
			iUi.UiRetry();
			return;
			}
		if (!caught && row >= 0 && row == iPressRow)
			{
			iFlash = ETrue;
			iFlashUntil = NowMs() + 120;
			iShowPressed = EFalse;
			Redraw();
			StartTicking();
			iUi.UiOpen(row);
			return;
			}
		}
	else if (iMode == ESources)
		{
		if (!caught && row >= 0 && row == iPressRow)
			{
			if (iSrc[row]->iKind != TPheSrc::EUser || InRemoveZone(aPos.iX))
				{
				iFlash = ETrue;
				iFlashUntil = NowMs() + 120;
				}
			iShowPressed = EFalse;
			Redraw();
			StartTicking();
			SourceAction(row, aPos.iX);
			return;
			}
		if (aPos.iY < iHeaderH && !caught)
			{
			iUi.UiBack();
			return;
			}
		}
	else
		{
		if (iDButtonDown && iDButtonOn && iDButtonRect.Contains(aPos))
			{
			iDButtonDown = EFalse;
			iUi.UiAction(iDetailRow);
			return;
			}
		if (shot >= 0 && !caught && ShotAt(aPos) == shot)
			{
			OpenShot(shot);
			return;
			}
		TInt extra = iDExtraDown;
		iDExtraDown = 0;
		if (extra == 1 && iDOpen && iDOpenRect.Contains(aPos))
			{
			Redraw();
			iUi.UiOpenApp();
			return;
			}
		if (extra == 2 && iDRemove && iDRemoveRect.Contains(aPos))
			{
			Redraw();
			iUi.UiUninstall();
			return;
			}
		if (extra)
			Redraw();
		if (aPos.iY < iHeaderH && !caught)
			{
			iUi.UiBack();
			return;
			}
		}
	iShowPressed = EFalse;
	iPressRow = -1;
	Redraw();
	}

void CPheCatalogueView::HandlePointerEventL(const TPointerEvent& aEvent)
	{
	if (iShotOpen >= 0)                             // a picture over the whole view
		{
		ShotPointer(aEvent);
		return;
		}
	switch (aEvent.iType)
		{
	case TPointerEvent::EButton1Down:
		PointerDown(aEvent.iPosition);
		break;
	case TPointerEvent::EDrag:
		PointerDrag(aEvent.iPosition);
		break;
	case TPointerEvent::EButton1Up:
		PointerUp(aEvent.iPosition);
		break;
	default:
		break;
		}
	}

TKeyResponse CPheCatalogueView::OfferKeyEventL(const TKeyEvent& aKey, TEventCode aType)
	{
	if (aType != EEventKey)
		return EKeyWasNotConsumed;
	TInt code = aKey.iCode;
	switch (code)                                   // no softkey bar: the hardware keys do its work
		{
	case EKeyDevice0:                               // left softkey = Options
		iUi.UiOptions();
		return EKeyWasConsumed;
	case EKeyDevice1:                               // right softkey / back
	case EKeyBackspace:
	case EKeyEscape:
		if (CloseShot())
			Redraw();
		else
			BarAction(0);
		return EKeyWasConsumed;
	default:
		break;
		}
	if (iMode == ESources)
		{
		TInt count = iSrc.Count();
		switch (code)
			{
		case EKeyUpArrow:
		case EKeyDownArrow:
			if (count == 0)
				return EKeyWasConsumed;
			if (!iSelShown)
				{
				iSelShown = ETrue;
				iSel = Max(0, Min(iSel, count - 1));
				}
			else
				iSel = Max(0, Min(count - 1, iSel + (code == EKeyUpArrow ? -1 : 1)));
			EnsureVisible(iSel);
			Redraw();
			return EKeyWasConsumed;
		case EKeyEnter:
		case EKeyDevice3:
			if (iSelShown && iSel >= 0 && iSel < count)
				SourceAction(iSel, -1);
			else if (count > 0)
				{
				iSelShown = ETrue;
				iSel = Max(0, Min(iSel, count - 1));
				Redraw();
				}
			return EKeyWasConsumed;
		default:
			return EKeyWasNotConsumed;
			}
		}
	if (iMode == EDetails)
		{
		if (iShotOpen >= 0)
			{
			if (code == EKeyLeftArrow || code == EKeyRightArrow)
				StepShot(code == EKeyLeftArrow ? -1 : 1);
			else if (code == EKeyEnter || code == EKeyDevice3)
				{
				CloseShot();
				Redraw();
				}
			return EKeyWasConsumed;
			}
		if ((code == EKeyLeftArrow || code == EKeyRightArrow) && !iShotRect.IsEmpty())
			{
			SelectShot(code == EKeyLeftArrow ? -1 : 1);
			return EKeyWasConsumed;
			}
		if ((code == EKeyEnter || code == EKeyDevice3) && iShotSel >= 0)
			{
			OpenShot(iShotSel);
			return EKeyWasConsumed;
			}
		iShotSel = -1;
		switch (code)
			{
		case EKeyUpArrow:
			ScrollTo(iOffset - Sc(80));
			Redraw();
			return EKeyWasConsumed;
		case EKeyDownArrow:
			ScrollTo(iOffset + Sc(80));
			Redraw();
			return EKeyWasConsumed;
		case EKeyEnter:
		case EKeyDevice3:
			if (iDButtonOn)
				iUi.UiAction(iDetailRow);
			return EKeyWasConsumed;
		default:
			return EKeyWasNotConsumed;
			}
		}
	TInt n = iRows.Count();
	switch (code)
		{
	case EKeyUpArrow:
	case EKeyDownArrow:
		if (n == 0)
			return EKeyWasConsumed;
		if (!iSelShown)
			{
			iSelShown = ETrue;
			if (iSel < 0)
				iSel = Min(n - 1, (iOffset + iRowH - 1) / iRowH);
			else if (iSel * iRowH + iRowH <= iOffset || iSel * iRowH >= iOffset + ViewH() - iHeaderH)
				iSel = Min(n - 1, (iOffset + iRowH - 1) / iRowH);
			}
		else
			iSel = Max(0, Min(n - 1, iSel + (code == EKeyUpArrow ? -1 : 1)));
		EnsureVisible(iSel);
		Redraw();
		iUi.UiIconWanted();
		return EKeyWasConsumed;
	case EKeyEnter:
	case EKeyDevice3:
		if (iSelShown && iSel >= 0 && iSel < n)
			iUi.UiOpen(iSel);
		else if (n > 0)
			{
			iSelShown = ETrue;
			if (iSel < 0)
				iSel = Min(n - 1, (iOffset + iRowH - 1) / iRowH);
			Redraw();
			}
		return EKeyWasConsumed;
	default:
		return EKeyWasNotConsumed;
		}
	}
