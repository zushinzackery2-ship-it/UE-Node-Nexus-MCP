#pragma once

class FAutomationTestBase;
class UMaterial;
struct FLinearColor;

void VerifyPreviewPixels(FAutomationTestBase& Test, UMaterial* Material, float Expected);
void VerifyPreviewColor(FAutomationTestBase& Test, UMaterial* Material, const FLinearColor& Expected);
