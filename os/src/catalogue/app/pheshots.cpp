// Copyright The Phorepoc Authors
// SPDX-License-Identifier: AGPL-3.0-only

// pheshots.cpp -- OURS: the pictures of an app's page (CPheCatalogueView's part for them). A strip above the description
// that moves sideways under the finger, and one picture at a time over the whole view after a tap. The pictures come from
// the same lazy loader as the icons: a place (KShotRow + n) in the strip, or KFullRow for the large one.
#include "pheui.h"

static const TRgb KShotPage(0x00, 0x00, 0x00);
static const TRgb KShotEmpty(0xe2, 0xe2, 0xe2);
static const TRgb KShotEdge(0xc8, 0xc8, 0xc8);
static const TRgb KShotRing(0x4d, 0x8e, 0xcc);
static const TRgb KShotDot(0x70, 0x70, 0x70);

void CPheCatalogueView::ClearShots()
	{
	CloseShot();
	delete iPageIcon;
	delete iPageMask;
	iPageIcon = NULL;
	iPageMask = NULL;
	iPageIconState = TPheRow::ENone;
	for (TInt i = 0; i < iShots.Count(); ++i)
		{
		delete iShots[i]->iUrl;
		delete iShots[i]->iPicture;
		delete iShots[i];
		}
	iShots.Reset();
	++iShotGeneration;                              // (a picture on its way belongs to the page that is gone)
	iShotX = 0;
	iShotXF = 0;
	iShotVel = 0;
	iShotW = 0;
	iShotSel = -1;
	iShotPress = -1;
	iShotDrag = EFalse;
	iShotRect = TRect();
	}

void CPheCatalogueView::AddShotL(const TDesC8& aUrl)
	{
	TPheShot* s = new (ELeave) TPheShot;
	s->iPicture = NULL;
	s->iState = TPheRow::ENone;
	s->iUrl = aUrl.Alloc();
	if (!s->iUrl || iShots.Append(s) != KErrNone)
		{
		delete s->iUrl;
		delete s;
		User::Leave(KErrNoMemory);
		}
	}

// ---- the loader's side

TInt CPheCatalogueView::GenerationOf(TInt aRow) const
	{
	return aRow == KFullRow ? iFullGeneration : aRow >= KPageIcon ? iShotGeneration : iGeneration;
	}

// still wanted: the row, or the picture, that was asked for is there
TBool CPheCatalogueView::Wants(TInt aRow, TInt aGeneration) const
	{
	if (aRow < 0 || aGeneration != GenerationOf(aRow))
		return EFalse;
	if (aRow == KFullRow)
		return iShotOpen >= 0 && iShotOpen < iShots.Count();
	if (aRow == KPageIcon)
		return iMode == EDetails && iDetailRow >= 0 && iDetailRow < iRows.Count();
	return aRow >= KShotRow ? aRow - KShotRow < iShots.Count() : aRow < iRows.Count();
	}

const TDesC8& CPheCatalogueView::RowIconUrl(TInt aRow) const
	{
	if (aRow == KFullRow)
		return *iShots[iShotOpen]->iUrl;
	if (aRow == KPageIcon)
		return *iRows[iDetailRow]->iIconUrl;
	return aRow >= KShotRow ? *iShots[aRow - KShotRow]->iUrl : *iRows[aRow]->iIconUrl;
	}

TInt CPheCatalogueView::PickShot() const
	{
	if (iShotOpen >= 0 && iFullState == TPheRow::ENone)
		return KFullRow;
	if (iPageIconState == TPheRow::ENone && iDetailRow >= 0 && iDetailRow < iRows.Count() && iRows[iDetailRow]->iIconUrl->Length())
		return KPageIcon;
	for (TInt i = 0; i < iShots.Count(); ++i)
		if (iShots[i]->iState == TPheRow::ENone)
			return KShotRow + i;
	return -1;
	}

// the size a picture is kept in: the strip's height, or as large as the view takes it (never larger than it is)
TSize CPheCatalogueView::ShotSize(TInt aRow, const TSize& aSource) const
	{
	if (aSource.iWidth <= 0 || aSource.iHeight <= 0)
		return TSize(1, 1);
	if (aRow != KFullRow)
		{
		const TInt h = ShotHeight();
		return TSize(Max(1, Min(aSource.iWidth * h / aSource.iHeight, Rect().Width() * 2)), h);
		}
	const TSize view = Rect().Size();
	TSize s(view.iWidth, aSource.iHeight * view.iWidth / aSource.iWidth);
	if (s.iHeight > view.iHeight)
		s = TSize(aSource.iWidth * view.iHeight / aSource.iHeight, view.iHeight);
	if (s.iWidth > aSource.iWidth)
		s = aSource;                                // (RenderShot enlarges it when it draws)
	return TSize(Max(1, s.iWidth), Max(1, s.iHeight));
	}

void CPheCatalogueView::SetShot(TInt aRow, CFbsBitmap* aPicture)
	{
	if (aRow == KFullRow)
		{
		delete iFullShot;
		iFullShot = aPicture;
		iFullState = TPheRow::EReady;
		Redraw();
		return;
		}
	TPheShot* s = iShots[aRow - KShotRow];
	delete s->iPicture;
	s->iPicture = aPicture;
	s->iState = TPheRow::EReady;
	if (iMode == EDetails && !Moving())
		Redraw();
	}

void CPheCatalogueView::MarkShot(TInt aRow, TInt aState)
	{
	if (aRow == KFullRow)
		iFullState = aState;
	else if (aRow - KShotRow < iShots.Count())
		{
		iShots[aRow - KShotRow]->iState = aState;
		if (aState == TPheRow::EFailed && iMode == EDetails && !Moving())
			Redraw();                               // (a picture that cannot be had leaves the strip)
		}
	}

// ---- the strip

TInt CPheCatalogueView::ShotHeight() const
	{
	return Max(Sc(120), Min(Sc(260), ViewH() - iHeaderH - Sc(40)));
	}

TInt CPheCatalogueView::ShotWidth(TInt aIndex) const
	{
	const TPheShot& s = *iShots[aIndex];
	if (s.iState == TPheRow::EFailed)
		return 0;
	return s.iPicture ? s.iPicture->SizeInPixels().iWidth : ShotHeight() * 9 / 16;
	}

// the left edge of a picture in the strip, before it is moved
TInt CPheCatalogueView::ShotLeft(TInt aIndex) const
	{
	TInt x = iMargin;
	for (TInt i = 0; i < aIndex; ++i)
		if (ShotWidth(i))
			x += ShotWidth(i) + Sc(10);
	return x;
	}

TInt CPheCatalogueView::ShotAt(const TPoint& aPos) const
	{
	if (!iShotRect.Contains(aPos))
		return -1;
	for (TInt i = 0; i < iShots.Count(); ++i)
		{
		const TInt x = ShotLeft(i) - iShotX;
		if (aPos.iX >= x && aPos.iX < x + ShotWidth(i))
			return i;
		}
	return -1;
	}

void CPheCatalogueView::ScrollShots(TInt aX)
	{
	iShotX = Max(0, Min(aX, iShotW - Rect().Width()));
	iShotXF = iShotX;
	}

// draws the strip at aY and moves aY past it
void CPheCatalogueView::DrawShots(TInt& aY)
	{
	iShotRect = TRect();
	iShotW = ShotLeft(iShots.Count());
	if (iShotW == iMargin)                          // none, or none that could be had
		return;
	iShotW += iMargin - Sc(10);
	if (iShotX > Max(0, iShotW - Rect().Width()))
		ScrollShots(iShotX);                        // (pictures that could not be had made it shorter)
	const TInt w = Rect().Width();
	const TInt h = ShotHeight();
	iShotRect = TRect(0, aY, w, aY + h);
	for (TInt i = 0; i < iShots.Count(); ++i)
		{
		const TInt sw = ShotWidth(i);
		const TInt x = ShotLeft(i) - iShotX;
		if (!sw || x >= w || x + sw <= 0 || aY >= ViewH() || aY + h <= iHeaderH)
			continue;
		const TRect r(TPoint(x, aY), TSize(sw, h));
		if (iShots[i]->iPicture)
			iFrameGc->BitBlt(r.iTl, iShots[i]->iPicture);
		iFrameGc->SetBrushStyle(iShots[i]->iPicture ? CGraphicsContext::ENullBrush : CGraphicsContext::ESolidBrush);
		iFrameGc->SetBrushColor(KShotEmpty);
		iFrameGc->SetPenStyle(CGraphicsContext::ESolidPen);
		iFrameGc->SetPenColor(KShotEdge);
		iFrameGc->DrawRect(r);
		iFrameGc->SetBrushStyle(CGraphicsContext::ENullBrush);
		if (i == iShotSel || i == iShotPress)
			{
			const TInt pw = Max(2, Sc(4));
			iFrameGc->SetPenSize(TSize(pw, pw));
			iFrameGc->SetPenColor(KShotRing);
			TRect ring(r);
			ring.Shrink(pw / 2, pw / 2);
			iFrameGc->DrawRect(ring);
			iFrameGc->SetPenSize(TSize(1, 1));
			}
		}
	aY += h + Sc(14);
	}

// left and right choose a picture of the strip
void CPheCatalogueView::SelectShot(TInt aStep)
	{
	TInt i = iShotSel;
	do
		i += aStep;
	while (i >= 0 && i < iShots.Count() && !ShotWidth(i));
	if (i < 0 || i >= iShots.Count())
		return;
	iShotSel = i;
	const TInt left = ShotLeft(i);
	if (left - iMargin < iShotX)
		ScrollShots(left - iMargin);
	else if (left + ShotWidth(i) + iMargin > iShotX + Rect().Width())
		ScrollShots(left + ShotWidth(i) + iMargin - Rect().Width());
	const TInt top = iShotRect.iTl.iY - iHeaderH + iOffset;
	const TInt room = ViewH() - iHeaderH;
	if (top < iOffset)
		ScrollTo(top);
	else if (top + iShotRect.Height() > iOffset + room)
		ScrollTo(top + iShotRect.Height() - room);
	Redraw();
	}

// the strip runs on after a flick; ETrue while it moves
TBool CPheCatalogueView::TickShots(TInt aMs)
	{
	if (iShotVel == 0)
		return EFalse;
	const TReal dts = TReal(aMs) / 1000.0;
	const TReal decel = TReal(Sc(500)) * dts;
	TReal v = iShotVel * (1.0 - 2.4 * dts);
	v = v > decel ? v - decel : v < -decel ? v + decel : 0;
	TReal x = iShotXF + v * dts;
	const TInt max = Max(0, iShotW - Rect().Width());
	if (x <= 0 || x >= max)
		{
		x = x <= 0 ? 0 : max;
		v = 0;
		}
	iShotXF = x;
	iShotX = TInt(x);
	iShotVel = (v > -TReal(Sc(30)) && v < TReal(Sc(30))) ? 0 : v;
	if (iShotVel == 0)
		iUi.UiIconWanted();
	return ETrue;
	}

// ---- one picture over the whole view

void CPheCatalogueView::OpenShot(TInt aIndex)
	{
	if (aIndex < 0 || aIndex >= iShots.Count() || !iShots[aIndex]->iPicture)
		return;
	delete iFullShot;
	iFullShot = NULL;
	iFullState = TPheRow::ENone;
	++iFullGeneration;
	iShotOpen = aIndex;
	iShotVel = 0;
	iFling = EFalse;
	Redraw();
	iUi.UiIconWanted();
	}

// back from the large picture; EFalse when none was open
TBool CPheCatalogueView::CloseShot()
	{
	if (iShotOpen < 0)
		return EFalse;
	iShotOpen = -1;
	delete iFullShot;
	iFullShot = NULL;
	iFullState = TPheRow::ENone;
	++iFullGeneration;
	iShotPress = -1;
	return ETrue;
	}

void CPheCatalogueView::StepShot(TInt aStep)
	{
	TInt i = iShotOpen + aStep;
	while (i >= 0 && i < iShots.Count() && !iShots[i]->iPicture)
		i += aStep;
	if (i >= 0 && i < iShots.Count())
		OpenShot(i);
	}

void CPheCatalogueView::RenderShot()
	{
	const TSize view = Rect().Size();
	iFrameGc->SetBrushStyle(CGraphicsContext::ESolidBrush);
	iFrameGc->SetBrushColor(KShotPage);
	iFrameGc->SetPenStyle(CGraphicsContext::ENullPen);
	iFrameGc->DrawRect(TRect(view));
	iFrameGc->SetBrushStyle(CGraphicsContext::ENullBrush);
	iFrameGc->SetPenStyle(CGraphicsContext::ESolidPen);
	const CFbsBitmap* b = iFullShot ? iFullShot : iShots[iShotOpen]->iPicture;   // (the small one until the large one is there)
	if (b)
		{
		const TSize s = b->SizeInPixels();
		TSize d(view.iWidth, s.iHeight * view.iWidth / s.iWidth);
		if (d.iHeight > view.iHeight)
			d = TSize(s.iWidth * view.iHeight / s.iHeight, view.iHeight);
		const TPoint at((view.iWidth - d.iWidth) / 2, (view.iHeight - d.iHeight) / 2);
		if (d == s)
			iFrameGc->BitBlt(at, b);
		else
			iFrameGc->DrawBitmap(TRect(at, d), b);
		}
	TInt n = 0;
	TInt place = 0;
	for (TInt i = 0; i < iShots.Count(); ++i)
		if (iShots[i]->iPicture)
			{
			if (i == iShotOpen)
				place = n;
			++n;
			}
	if (n < 2)
		return;
	const TInt step = Sc(18);                       // which of them it is: a row of dots
	const TInt dot = Sc(8);
	TInt x = (view.iWidth - (n - 1) * step - dot) / 2;
	iFrameGc->SetPenStyle(CGraphicsContext::ENullPen);
	iFrameGc->SetBrushStyle(CGraphicsContext::ESolidBrush);
	for (TInt i = 0; i < n; ++i, x += step)
		{
		iFrameGc->SetBrushColor(i == place ? KShotRing : KShotDot);
		iFrameGc->DrawEllipse(TRect(TPoint(x, view.iHeight - Sc(16)), TSize(dot, dot)));
		}
	iFrameGc->SetBrushStyle(CGraphicsContext::ENullBrush);
	iFrameGc->SetPenStyle(CGraphicsContext::ESolidPen);
	}

// a tap closes it, a swipe goes to the next or the one before
void CPheCatalogueView::ShotPointer(const TPointerEvent& aEvent)
	{
	if (aEvent.iType == TPointerEvent::EButton1Down)
		{
		iShotDown = ETrue;
		iDownPos = aEvent.iPosition;
		}
	else if (aEvent.iType == TPointerEvent::EButton1Up && iShotDown)
		{
		iShotDown = EFalse;
		const TInt dx = aEvent.iPosition.iX - iDownPos.iX;
		const TInt dy = aEvent.iPosition.iY - iDownPos.iY;
		if (Abs(dx) > Sc(30) && Abs(dx) > Abs(dy))
			StepShot(dx < 0 ? 1 : -1);
		else if (Abs(dx) <= Sc(10) && Abs(dy) <= Sc(10))
			{
			CloseShot();
			Redraw();
			}
		}
	}
