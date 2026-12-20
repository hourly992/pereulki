#include "PereulkiSnowTrial.h"

#include "Components/CapsuleComponent.h"
#include "Components/SceneComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Engine/Texture2D.h"
#include "Engine/World.h"
#include "GameFramework/Character.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "GameFramework/Controller.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Math/RotationMatrix.h"
#include "ProceduralMeshComponent.h"

namespace
{
    // Высокое разрешение сетки (2.6 см) — живой рваный край полосы без прямоугольных ступенек на дорожке дома №5.
    constexpr double Spacing = 2.6;             // 2.6 см
    constexpr int32 Columns = 279;              // 722.8 см по X: [940, 1662.8]
    constexpr int32 Rows = 179;                 // 462.8 см по Y: [740, 1202.8]
    constexpr int32 FloorColumns = 19;
    constexpr int32 FloorRows = 13;

    const FVector2D SurfaceMin(940.0, 740.0);
    const FVector2D SurfaceSize((Columns - 1) * Spacing, (Rows - 1) * Spacing);
    const FVector2D ClearMin(1120.0, 758.0);
    const FVector2D ClearMax(1480.0, 1135.0);
    const FVector2D StripCenter = (ClearMin + ClearMax) * 0.5;

    constexpr float CrustOffsetZ = 2.0f;        // +2.0 см над плиткой (полностью скрывает сетку плитки)
    constexpr float ClearedSinkZ = 2.8f;        // мягкое погружение ниже белого наста ТОЛЬКО в реально расчищенных ячейках
    // ТОЧНЫЙ хитбокс по геометрии 3D-ковша SM_PlayerSnowShovel (BBOX Y=[-18.58, +18.58], лезвие X=0.0).
    constexpr double RealBladeHalfWidth = 18.58;
    constexpr double WallCrumbleBand = 2.00;    // живая осыпающаяся кромка строго у борта ковша (вне 20.58 см снег 100% нетронут!)
    constexpr double BladeCapacity = 38000.0;   // ~1.0-1.2 м прохода по неровному снегу -> полный ковш
    constexpr double MinManualThrowLoad = 1400.0;
    constexpr float TossDuration = 0.40f;
    constexpr float BurstDuration = 0.22f;
    constexpr int32 FlakeCount = 24;
    constexpr float MaxReposeDelta = 1.25f;     // мягкий естественный откос на шаге 2.6 см (~26°)
    constexpr int32 MaxActiveParticles = 580;   // выразительные комья, камешки и крошка без мусора и просадки FPS
    constexpr int32 MaxPileParticles = 340;     // живая россыпь комьев и камешков на поверхности сугроба
    constexpr int32 MinKeepPileParticles = 190;
    constexpr int32 MaxStripParticles = 140;    // осыпавшиеся с краёв полосы комья и камешки вдоль живых стенок (подбираются обратно)
    constexpr float ParticleCompactionAge = 12.0f;
    constexpr double GravityZ = -980.0;
    constexpr int32 NumShovelPresets = 10;

    // Точная карта высоты верхней поверхности полотна ковша SM_PlayerSnowShovel (17x17, трассировка из SnowShovel-3Dstudio.3ds).
    // X: [-33..-1] см с шагом 2 см; Y: [-16..+16] см с шагом 2 см.
    static constexpr float ScoopTopZTable[17][17] = {
        { 6.86f, 6.81f, 6.77f, 6.72f, 6.68f, 6.64f, 6.60f,14.15f,16.33f,14.15f, 6.60f, 6.64f, 6.68f, 6.72f, 6.77f, 6.81f, 6.86f },
        { 5.85f, 5.81f, 5.77f, 5.74f, 5.70f, 6.04f, 5.63f,11.09f,14.36f,11.09f, 5.63f, 6.04f, 5.70f, 5.74f, 5.77f, 5.81f, 5.85f },
        { 4.84f, 4.81f, 4.78f, 4.75f, 4.72f, 5.07f, 4.66f, 8.89f,12.44f, 8.89f, 4.66f, 5.07f, 4.72f, 4.75f, 4.78f, 4.81f, 4.84f },
        { 3.83f, 3.81f, 3.78f, 3.76f, 3.74f, 4.09f, 3.70f, 7.02f,10.68f, 7.02f, 3.70f, 4.09f, 3.74f, 3.76f, 3.78f, 3.81f, 3.83f },
        { 2.82f, 2.80f, 2.79f, 2.77f, 2.76f, 3.12f, 2.73f, 5.50f, 9.13f, 5.50f, 2.73f, 3.12f, 2.76f, 2.77f, 2.79f, 2.80f, 2.82f },
        { 2.14f, 2.12f, 2.12f, 2.11f, 2.10f, 2.45f, 2.09f, 4.40f, 7.71f, 4.40f, 2.09f, 2.45f, 2.10f, 2.11f, 2.12f, 2.12f, 2.14f },
        { 1.51f, 1.51f, 1.51f, 1.50f, 1.50f, 1.85f, 1.49f, 3.50f, 6.35f, 3.50f, 1.49f, 1.85f, 1.50f, 1.50f, 1.51f, 1.51f, 1.51f },
        { 0.96f, 0.96f, 0.96f, 0.96f, 0.96f, 1.30f, 0.96f, 2.66f, 5.28f, 2.66f, 0.96f, 1.30f, 0.96f, 0.96f, 0.96f, 0.96f, 0.96f },
        { 0.73f, 0.72f, 0.72f, 0.72f, 0.72f, 1.06f, 0.72f, 1.76f, 4.43f, 1.76f, 0.72f, 1.06f, 0.72f, 0.72f, 0.72f, 0.72f, 0.73f },
        { 0.61f, 0.61f, 0.61f, 0.61f, 0.61f, 0.61f, 0.61f, 1.15f, 3.76f, 1.15f, 0.61f, 0.61f, 0.61f, 0.61f, 0.61f, 0.61f, 0.61f },
        { 0.65f, 0.65f, 0.65f, 0.65f, 0.65f, 0.65f, 0.65f, 0.79f, 3.46f, 0.79f, 0.65f, 0.65f, 0.65f, 0.65f, 0.65f, 0.65f, 0.65f },
        { 0.70f, 0.70f, 0.70f, 0.70f, 0.70f, 0.70f, 0.70f, 0.70f, 3.14f, 0.70f, 0.70f, 0.70f, 0.70f, 0.70f, 0.70f, 0.70f, 0.70f },
        { 0.75f, 0.75f, 0.75f, 0.75f, 0.75f, 0.75f, 0.75f, 0.75f, 2.85f, 0.75f, 0.75f, 0.75f, 0.75f, 0.75f, 0.75f, 0.75f, 0.75f },
        { 0.80f, 0.80f, 0.80f, 0.80f, 0.80f, 0.80f, 0.80f, 0.80f, 2.60f, 0.80f, 0.80f, 0.80f, 0.80f, 0.80f, 0.80f, 0.80f, 0.80f },
        { 0.84f, 0.84f, 0.84f, 0.84f, 0.84f, 0.84f, 0.84f, 0.84f, 2.24f, 0.84f, 0.84f, 0.84f, 0.84f, 0.84f, 0.84f, 0.84f, 0.84f },
        { 0.89f, 0.89f, 0.89f, 0.89f, 0.89f, 0.89f, 0.89f, 0.89f, 0.89f, 0.89f, 0.89f, 0.89f, 0.89f, 0.89f, 0.89f, 0.89f, 0.89f },
        { 1.04f, 0.95f, 0.94f, 0.94f, 0.94f, 0.94f, 0.94f, 0.94f, 0.94f, 0.94f, 0.94f, 0.94f, 0.94f, 0.94f, 0.94f, 0.95f, 1.04f },
    };

    float ScoopSurfaceZ(double LocalX, double LocalY)
    {
        const double GX = FMath::Clamp((LocalX + 33.0) * 0.5, 0.0, 16.0);
        const double GY = FMath::Clamp((LocalY + 16.0) * 0.5, 0.0, 16.0);
        const int32 IX = FMath::Min(FMath::FloorToInt(GX), 15);
        const int32 IY = FMath::Min(FMath::FloorToInt(GY), 15);
        const float FX = static_cast<float>(GX - IX);
        const float FY = static_cast<float>(GY - IY);
        const float A = FMath::Lerp(ScoopTopZTable[IX][IY], ScoopTopZTable[IX][IY + 1], FY);
        const float B = FMath::Lerp(ScoopTopZTable[IX + 1][IY], ScoopTopZTable[IX + 1][IY + 1], FY);
        return FMath::Lerp(A, B, FX);
    }

    bool IsInsideShaftCollar(double LocalX, double LocalY)
    {
        return LocalX < -21.5 && FMath::Abs(LocalY) < 3.5;
    }

    double Smooth01(double T)
    {
        T = FMath::Clamp(T, 0.0, 1.0);
        return T * T * (3.0 - 2.0 * T);
    }

    double WalkwayLeftX(double WorldYCm)
    {
        return ClearMin.X
            + 9.0 * FMath::PerlinNoise2D(FVector2D(WorldYCm / 46.0, 2.3))
            + 4.5 * FMath::PerlinNoise2D(FVector2D(WorldYCm / 18.0, -5.7));
    }

    double WalkwayRightX(double WorldYCm)
    {
        return ClearMax.X
            + 9.0 * FMath::PerlinNoise2D(FVector2D(WorldYCm / 46.0, 9.1))
            + 4.5 * FMath::PerlinNoise2D(FVector2D(WorldYCm / 18.0, 4.4));
    }

    double House5PortalShelter(double WorldXCm, double WorldYCm)
    {
        const double Wx = WorldXCm * 0.01;
        const double Wy = WorldYCm * 0.01;
        const double Dx = FMath::Abs(Wx - 13.0);
        const double XMask = 1.0 - Smooth01((Dx - 1.25) / 0.85);
        const double EdgeY = 8.95 - 0.30 * FMath::Square(Dx / 1.5);
        const double YMask = (1.0 - Smooth01((Wy - EdgeY) / 0.95)) * Smooth01((Wy - 5.45) / 0.25);
        return XMask * YMask;
    }

    double ClearableZoneMask(double WorldXCm, double WorldYCm)
    {
        const double LeftX = WalkwayLeftX(WorldYCm);
        const double RightX = WalkwayRightX(WorldYCm);
        const double Dx = FMath::Max(0.0, FMath::Max(LeftX - WorldXCm, WorldXCm - RightX));
        const double Dy = FMath::Max(0.0, FMath::Max(ClearMin.Y - WorldYCm, WorldYCm - ClearMax.Y));
        return 1.0 - Smooth01(FMath::Sqrt(Dx * Dx + Dy * Dy) / 56.0);
    }

    bool IsOnSteps(double WorldXCm, double WorldYCm)
    {
        return WorldXCm >= 1178.0 && WorldXCm <= 1422.0 && WorldYCm < 758.0;
    }

    bool IsInsideClearable(double WorldXCm, double WorldYCm)
    {
        return WorldXCm >= WalkwayLeftX(WorldYCm) && WorldXCm <= WalkwayRightX(WorldYCm) &&
            WorldYCm >= ClearMin.Y && WorldYCm <= ClearMax.Y &&
            !IsOnSteps(WorldXCm, WorldYCm);
    }

    // 3 разных гранёных шаблона: неровный комок снега (12 вершин / 20 граней), угловатый снежный камешек (8/12) и мелкая крошка (6/8).
    struct FPolyTemplate
    {
        TArray<FVector> UnitDirs;
        TArray<int32> Tris;

        void OrientOutward()
        {
            for (int32 K = 0; K < Tris.Num(); K += 3)
            {
                const int32 A = Tris[K];
                const int32 B = Tris[K + 1];
                const int32 C = Tris[K + 2];
                const FVector N = FVector::CrossProduct(UnitDirs[C] - UnitDirs[A], UnitDirs[B] - UnitDirs[A]);
                const FVector Mid = UnitDirs[A] + UnitDirs[B] + UnitDirs[C];
                if (FVector::DotProduct(N, Mid) < 0.0)
                {
                    Swap(Tris[K + 1], Tris[K + 2]);
                }
            }
        }
    };

    const FPolyTemplate& GetClumpTemplate()
    {
        static const FPolyTemplate Instance = []()
        {
            FPolyTemplate T;
            const double Phi = 1.61803398875;
            const FVector RawV[12] = {
                FVector(-1,  Phi, 0), FVector( 1,  Phi, 0), FVector(-1, -Phi, 0), FVector( 1, -Phi, 0),
                FVector( 0, -1,  Phi), FVector( 0,  1,  Phi), FVector( 0, -1, -Phi), FVector( 0,  1, -Phi),
                FVector( Phi, 0, -1), FVector( Phi, 0,  1), FVector(-Phi, 0, -1), FVector(-Phi, 0,  1)
            };
            T.UnitDirs.Reserve(12);
            for (int32 I = 0; I < 12; ++I)
            {
                T.UnitDirs.Add(RawV[I].GetSafeNormal());
            }
            const int32 RawT[60] = {
                0,11,5,  0,5,1,   0,1,7,   0,7,10,  0,10,11,
                1,5,9,   5,11,4,  11,10,2, 10,7,6,  7,1,8,
                3,9,4,   3,4,2,   3,2,6,   3,6,8,   3,8,9,
                4,9,5,   2,4,11,  6,2,10,  8,6,7,   9,8,1
            };
            T.Tris.Append(RawT, 60);
            T.OrientOutward();
            return T;
        }();
        return Instance;
    }

    const FPolyTemplate& GetPebbleTemplate()
    {
        static const FPolyTemplate Instance = []()
        {
            // Угловатый асимметричный многогранник снежного камешка (не шарик и не куб — 8 вершин, 12 граней).
            FPolyTemplate T;
            const FVector RawV[8] = {
                FVector( 0.12,  0.08,  1.00), // верхняя грань
                FVector(-0.10, -0.06, -0.92), // нижняя опора
                FVector( 0.96,  0.18,  0.22),
                FVector( 0.26,  0.94, -0.14),
                FVector(-0.88,  0.34,  0.28),
                FVector(-0.42, -0.88, -0.18),
                FVector( 0.56, -0.76,  0.24),
                FVector(-0.74, -0.44,  0.46)
            };
            T.UnitDirs.Reserve(8);
            for (int32 I = 0; I < 8; ++I)
            {
                T.UnitDirs.Add(RawV[I].GetSafeNormal());
            }
            const int32 RawT[36] = {
                0,2,3,   0,3,4,   0,4,7,   0,7,6,   0,6,2,
                1,3,2,   1,4,3,   1,5,4,   1,6,5,   1,2,6,
                4,5,7,   7,5,6
            };
            T.Tris.Append(RawT, 36);
            T.OrientOutward();
            return T;
        }();
        return Instance;
    }

    const FPolyTemplate& GetCrumbTemplate()
    {
        static const FPolyTemplate Instance = []()
        {
            FPolyTemplate T;
            T.UnitDirs = {
                FVector( 1,  0.12,  0.08).GetSafeNormal(),
                FVector(-1, -0.08,  0.10).GetSafeNormal(),
                FVector(-0.10,  1, -0.06).GetSafeNormal(),
                FVector( 0.14, -1,  0.08).GetSafeNormal(),
                FVector( 0.06, -0.08,  1).GetSafeNormal(),
                FVector(-0.08,  0.06, -1).GetSafeNormal()
            };
            const int32 RawT[24] = {
                4,0,2,  4,2,1,  4,1,3,  4,3,0,
                5,2,0,  5,1,2,  5,3,1,  5,0,3
            };
            T.Tris.Append(RawT, 24);
            T.OrientOutward();
            return T;
        }();
        return Instance;
    }

    // Вспомогательная отрисовка одного органического бугристого снежного тела с мягким снежным рассеиванием (БЕЗ тёмно-серого гравия!).
    void AppendSingleSnowLobe(const FPolyTemplate& Tpl, float SmoothBlend, float FlatBottom,
        const FVector& Center, const FQuat& Quat, const FVector& Scale, uint32 Seed, float BrightnessAO,
        TArray<FVector>& OutVerts, TArray<FVector>& OutNormals, TArray<FVector2D>& OutUVs,
        TArray<FLinearColor>& OutColors, TArray<int32>& OutIndices)
    {
        const int32 NumV = Tpl.UnitDirs.Num();
        FVector LocalVerts[12];
        FVector WorldPos[12];
        FVector SmoothNorms[12];

        uint32 H = Seed * 747796405u + 2891336453u;
        const auto NextRand01 = [&H]() -> double
        {
            H = H * 1664525u + 1013904223u;
            return static_cast<double>((H >> 8) & 0xFFFFu) / 65535.0;
        };

        // Мягкие природные сколы снега — убирают «шарики», но не превращают снег в острые стеклянные осколки.
        const FVector CutN1 = FVector(NextRand01() * 2.0 - 1.0, NextRand01() * 2.0 - 1.0, NextRand01() * 0.8 + 0.15).GetSafeNormal();
        const FVector CutN2 = FVector(NextRand01() * 2.0 - 1.0, NextRand01() * 2.0 - 1.0, NextRand01() * 1.2 - 0.4).GetSafeNormal();
        const double CutD1 = 0.62 + 0.22 * NextRand01();
        const double CutD2 = 0.64 + 0.22 * NextRand01();
        const float SeedU = static_cast<float>(NextRand01() * 3.7);
        const float SeedV = static_cast<float>(NextRand01() * 3.7);

        for (int32 V = 0; V < NumV; ++V)
        {
            FVector D = Tpl.UnitDirs[V];
            const double Dot1 = FVector::DotProduct(D, CutN1);
            if (Dot1 > CutD1)
            {
                D -= CutN1 * ((Dot1 - CutD1) * 0.56);
            }
            const double Dot2 = FVector::DotProduct(D, CutN2);
            if (Dot2 > CutD2)
            {
                D -= CutN2 * ((Dot2 - CutD2) * 0.52);
            }
            const double Jx = 0.80 + 0.42 * NextRand01();
            const double Jy = 0.80 + 0.42 * NextRand01();
            const double Jz = 0.78 + 0.40 * NextRand01();
            const double FlatZ = D.Z < 0.0 ? D.Z * FlatBottom : D.Z;
            LocalVerts[V] = FVector(D.X * Scale.X * Jx, D.Y * Scale.Y * Jy, FlatZ * Scale.Z * Jz);
            WorldPos[V] = Center + Quat.RotateVector(LocalVerts[V]);
            SmoothNorms[V] = FVector::ZeroVector;
        }

        const int32 NumTris = Tpl.Tris.Num() / 3;
        FVector FaceNorms[20];
        for (int32 T = 0; T < NumTris; ++T)
        {
            const int32 A = Tpl.Tris[T * 3];
            const int32 B = Tpl.Tris[T * 3 + 1];
            const int32 C = Tpl.Tris[T * 3 + 2];
            const FVector FN = FVector::CrossProduct(WorldPos[C] - WorldPos[A], WorldPos[B] - WorldPos[A]);
            FaceNorms[T] = FN.GetSafeNormal();
            SmoothNorms[A] += FN;
            SmoothNorms[B] += FN;
            SmoothNorms[C] += FN;
        }

        for (int32 T = 0; T < NumTris; ++T)
        {
            const int32 Idx[3] = { Tpl.Tris[T * 3], Tpl.Tris[T * 3 + 1], Tpl.Tris[T * 3 + 2] };
            const FVector& FN = FaceNorms[T];
            const int32 BaseOut = OutVerts.Num();
            for (int32 K = 0; K < 3; ++K)
            {
                const int32 VI = Idx[K];
                const FVector SN = SmoothNorms[VI].GetSafeNormal();
                const FVector RawN = FMath::Lerp(FN, SN, SmoothBlend).GetSafeNormal();
                // Высокое внутреннее рассеивание настоящего белого снега (как на эталонных фото #1 и #2):
                // складки дают мягкую холодную тень, но ни одна грань не темнеет до серого камня!
                const FVector SnowN = FVector(
                    RawN.X * 0.72,
                    RawN.Y * 0.72,
                    FMath::Lerp(0.48, 1.0, (RawN.Z + 1.0) * 0.5)).GetSafeNormal();

                OutVerts.Add(WorldPos[VI]);
                OutNormals.Add(SnowN);

                const FVector& LV = LocalVerts[VI];
                const float U = SeedU + static_cast<float>(LV.X * 0.08 + LV.Z * 0.05);
                const float VCoord = SeedV + static_cast<float>(LV.Y * 0.08 - LV.Z * 0.04);
                OutUVs.Add(FVector2D(U, VCoord));

                const float FacetLight = FMath::Lerp(0.74f, 1.0f, static_cast<float>(Smooth01((RawN.Z + 0.55) / 1.50)));
                const float FinalR = FMath::Clamp(FacetLight * BrightnessAO, 0.58f, 1.0f);
                OutColors.Add(FLinearColor(FinalR, 1.0f, 0.f, 1.f));
            }
            OutIndices.Append({ BaseOut, BaseOut + 1, BaseOut + 2 });
        }
    }

    // Органический живой комок снега (составной бугристый комок из основного ядра + 2 слипшихся долей как на фото), камешек или крошка!
    void AppendSnowPiece(int32 KindInt, const FVector& Center, const FQuat& Quat,
        const FVector& Scale, uint32 Seed, float DarknessAO,
        TArray<FVector>& OutVerts, TArray<FVector>& OutNormals, TArray<FVector2D>& OutUVs,
        TArray<FLinearColor>& OutColors, TArray<int32>& OutIndices)
    {
        if (KindInt == 0)
        {
            // Главный бугристый комок + 2 слипшиеся боковые доли — живой силуэт настоящего снежного комка, а не гранёный камень!
            AppendSingleSnowLobe(GetClumpTemplate(), 0.54f, 0.45f, Center, Quat, Scale, Seed, DarknessAO,
                OutVerts, OutNormals, OutUVs, OutColors, OutIndices);

            uint32 H = Seed * 1664525u + 1013904223u;
            const auto R01 = [&H]() -> double { H = H * 1664525u + 1013904223u; return static_cast<double>((H >> 8) & 0xFFFFu) / 65535.0; };
            for (int32 Lobe = 0; Lobe < 2; ++Lobe)
            {
                const double Ang = Lobe * 3.1 + R01() * 1.4;
                const FVector LocalOff(
                    FMath::Cos(Ang) * Scale.X * (0.42 + 0.22 * R01()),
                    FMath::Sin(Ang) * Scale.Y * (0.42 + 0.22 * R01()),
                    Scale.Z * (-0.12 + 0.34 * R01()));
                const FVector SubScale = Scale * (0.50 + 0.22 * R01());
                const FQuat SubQuat = Quat * FRotator(static_cast<float>(R01() * 50.0 - 25.0),
                    static_cast<float>(R01() * 360.0), static_cast<float>(R01() * 50.0 - 25.0)).Quaternion();
                AppendSingleSnowLobe(GetPebbleTemplate(), 0.48f, 0.55f,
                    Center + Quat.RotateVector(LocalOff), SubQuat, SubScale,
                    Seed + static_cast<uint32>(Lobe * 7919 + 313), DarknessAO * 0.97f,
                    OutVerts, OutNormals, OutUVs, OutColors, OutIndices);
            }
        }
        else if (KindInt == 1)
        {
            // Неровный бугристый снежный камешек (12-вершинная мягко-ломаная форма, не шарик и не куб).
            AppendSingleSnowLobe(GetClumpTemplate(), 0.44f, 0.58f, Center, Quat, Scale, Seed, DarknessAO,
                OutVerts, OutNormals, OutUVs, OutColors, OutIndices);
        }
        else
        {
            // Мелкая пушисто-угловатая снежная крошка.
            AppendSingleSnowLobe(GetCrumbTemplate(), 0.34f, 0.62f, Center, Quat, Scale, Seed, DarknessAO,
                OutVerts, OutNormals, OutUVs, OutColors, OutIndices);
        }
    }

    void ConfigureVisual(UPrimitiveComponent& Component)
    {
        Component.SetMobility(EComponentMobility::Movable);
        Component.SetCollisionEnabled(ECollisionEnabled::NoCollision);
        Component.SetGenerateOverlapEvents(false);
        Component.SetCanEverAffectNavigation(false);
        Component.bAffectDistanceFieldLighting = false;
        Component.bAffectDynamicIndirectLighting = false;
        Component.bUseAsOccluder = false;
        Component.SetReceivesDecals(false);
        Component.SetCastShadow(false);
    }

    UMaterialInstanceDynamic* ToolMaterial(UObject& Owner, const FLinearColor& Color)
    {
        UMaterialInterface* Base = LoadObject<UMaterialInterface>(nullptr,
            TEXT("/Engine/BasicShapes/BasicShapeMaterial.BasicShapeMaterial"));
        if (!Base)
        {
            return nullptr;
        }
        UMaterialInstanceDynamic* Material = UMaterialInstanceDynamic::Create(Base, &Owner);
        Material->SetVectorParameterValue(TEXT("Color"), Color);
        return Material;
    }

    // Органический рваный край снежного пласта в ковше (НИКАКИХ прямых резов по линейке как раньше — как на эталонном фото #2!).
    float EvaluateBedHeightLocal(float XMin, float XMax, float YMin, float YMax,
        float PeakH, float BiasY, float Rough, uint32 BedSeed, double LX, double LY)
    {
        if (IsInsideShaftCollar(LX, LY))
        {
            return 0.f;
        }
        const FVector2D Shift(static_cast<double>((BedSeed * 31u) % 71u), static_cast<double>((BedSeed * 53u) % 67u));
        // Живая рваная граница пласта по X и Y (искривлена шумом Перлина, чтобы асимметричные пресеты выглядели как на фото #2!).
        const double WarpX = 2.8 * FMath::PerlinNoise2D(FVector2D(LY / 7.2, 1.7) + Shift)
            + 1.3 * FMath::PerlinNoise2D(FVector2D(LY / 3.2, -4.1) - Shift);
        const double WarpY = 3.6 * FMath::PerlinNoise2D(FVector2D(LX / 7.5, -2.3) + Shift)
            + 1.7 * FMath::PerlinNoise2D(FVector2D(LX / 3.4, 5.2) - Shift);
        const double WX = LX + WarpX * (XMax - XMin < 30.0 ? 1.0 : 0.45);
        const double WY = LY + WarpY * (YMax - YMin < 31.0 ? 1.0 : 0.35);

        if (WX < XMin || WX > XMax || WY < YMin || WY > YMax)
        {
            return 0.f;
        }
        const double TX = (WX - XMin) / FMath::Max(1.0, static_cast<double>(XMax - XMin));
        const double TY = (WY - YMin) / FMath::Max(1.0, static_cast<double>(YMax - YMin));
        const double EdgeX = Smooth01(TX / 0.14) * Smooth01((1.0 - TX) / 0.14);
        const double EdgeY = Smooth01(TY / 0.14) * Smooth01((1.0 - TY) / 0.14);
        const double CenterY = FMath::Lerp(static_cast<double>(YMin), static_cast<double>(YMax), 0.5 + 0.30 * BiasY);
        const double DistY = FMath::Abs(WY - CenterY) / FMath::Max(4.0, static_cast<double>(YMax - YMin) * 0.56);
        const double Dome = (0.62 + 0.38 * Smooth01(1.0 - DistY)) * (0.72 + 0.28 * Smooth01(1.0 - FMath::Abs(TX - 0.42) * 1.40));
        const double Lump = 1.0 + Rough * (0.44 * FMath::PerlinNoise2D(FVector2D(LX, LY) / 8.0 + Shift)
            + 0.30 * FMath::PerlinNoise2D(FVector2D(LX, LY) / 3.8 - Shift));
        return static_cast<float>(FMath::Max(0.0, PeakH * EdgeX * EdgeY * Dome * Lump));
    }
}

APereulkiSnowTrial::APereulkiSnowTrial()
{
    SetRootComponent(CreateDefaultSubobject<USceneComponent>(TEXT("SnowTrialRoot")));
}

FVector APereulkiSnowTrial::Approach()
{
    return FVector(1300.0, 1145.0, 0.0);
}

bool APereulkiSnowTrial::IsNear(const FVector& Position)
{
    return Position.X >= 900.0 && Position.X <= 1700.0 &&
        Position.Y >= 710.0 && Position.Y <= 1420.0 &&
        Position.Z >= 35.0 && Position.Z <= 210.0;
}

float APereulkiSnowTrial::GetBladeFillRatio() const
{
    return static_cast<float>(FMath::Clamp(BladeLoad / BladeCapacity, 0.0, 1.0));
}

bool APereulkiSnowTrial::IsBladeFull() const
{
    return BladeLoad >= BladeCapacity * 0.995;
}

void APereulkiSnowTrial::KeepSnowTexturesSharp()
{
    for (UTexture2D* Tex : Snow004Textures)
    {
        if (Tex)
        {
            Tex->SetForceMipLevelsToBeResident(60.0f);
        }
    }
}

bool APereulkiSnowTrial::FindFloor(const FVector2D& Site, FVector& Foot, FVector* Normal) const
{
    FHitResult Hit;
    const FCollisionQueryParams Query(SCENE_QUERY_STAT(PereulkiSnowTrialFloor), true, this);
    if (!GetWorld()->LineTraceSingleByChannel(Hit, FVector(Site, 38.0), FVector(Site, -25.0), ECC_WorldStatic, Query) ||
        Hit.ImpactNormal.Z < 0.85 || !FMath::IsWithinInclusive(Hit.ImpactPoint.Z, -3.0, 21.0))
    {
        return false;
    }
    Foot = Hit.ImpactPoint;
    if (Normal)
    {
        *Normal = Hit.ImpactNormal;
    }
    return true;
}

bool APereulkiSnowTrial::SetStandingPose(APawn& Pawn, const FVector2D& Position) const
{
    ACharacter* Character = Cast<ACharacter>(&Pawn);
    FVector Foot;
    if (!Character || !FindFloor(Position, Foot))
    {
        return false;
    }
    Character->GetCharacterMovement()->StopMovementImmediately();
    Character->SetActorLocation(Foot + FVector(0, 0, Character->GetCapsuleComponent()->GetScaledCapsuleHalfHeight() + 2.0),
        false, nullptr, ETeleportType::TeleportPhysics);
    return true;
}

bool APereulkiSnowTrial::Initialize()
{
    // Чёткий материал M_Snow004_WalkwayCrisp на исходных 2K-картах Snow 004 (только для дорожки дома №5 и лопаты; остальной двор не тронут).
    FreshSnowMaterial = LoadObject<UMaterialInterface>(nullptr,
        TEXT("/Game/Pereulki/Gameplay/SnowTrial/M_Snow004_WalkwayCrisp.M_Snow004_WalkwayCrisp"));
    if (!FreshSnowMaterial)
    {
        FreshSnowMaterial = LoadObject<UMaterialInterface>(nullptr,
            TEXT("/Game/Pereulki/StreetSnow/FreshPaving/M_Snow004_FreshPaving.M_Snow004_FreshPaving"));
    }
    CrustMaterial = LoadObject<UMaterialInterface>(nullptr,
        TEXT("/Game/Pereulki/Gameplay/SnowTrial/M_Snow004_Loose.M_Snow004_Loose"));
    PlayerShovelMeshAsset = LoadObject<UStaticMesh>(nullptr,
        TEXT("/Game/Pereulki/Gameplay/SnowTrial/Shovel/SM_PlayerSnowShovel.SM_PlayerSnowShovel"));

    Snow004Textures.Reset();
    for (const TCHAR* TexPath : {
        TEXT("/Game/Pereulki/Gameplay/SnowTrial/T_Snow004_Color.T_Snow004_Color"),
        TEXT("/Game/Pereulki/Gameplay/SnowTrial/T_Snow004_NormalDX.T_Snow004_NormalDX"),
        TEXT("/Game/Pereulki/Gameplay/SnowTrial/T_Snow004_Roughness.T_Snow004_Roughness") })
    {
        if (UTexture2D* Tex = LoadObject<UTexture2D>(nullptr, TexPath))
        {
            Snow004Textures.Add(Tex);
        }
    }
    KeepSnowTexturesSharp();

    if (!FreshSnowMaterial || !CrustMaterial || !PlayerShovelMeshAsset || Snow004Textures.Num() < 3)
    {
        UE_LOG(LogTemp, Error, TEXT("Уборка снега у дома №5: отсутствуют M_Snow004_WalkwayCrisp, M_Snow004_Loose, T_Snow004_* или SM_PlayerSnowShovel."));
        return false;
    }

    WalkwaySnowMID = UMaterialInstanceDynamic::Create(FreshSnowMaterial, this);
    WalkwaySnowMID->SetScalarParameterValue(TEXT("ChunkMode"), 0.0f);
    ChunkSnowMID = UMaterialInstanceDynamic::Create(FreshSnowMaterial, this);
    ChunkSnowMID->SetScalarParameterValue(TEXT("ChunkMode"), 1.0f);
    CrustSnowMID = UMaterialInstanceDynamic::Create(FreshSnowMaterial, this);
    CrustSnowMID->SetScalarParameterValue(TEXT("ChunkMode"), 0.0f);

    BuildAllTenShovelPresets();
    return BuildLayers();
}

void APereulkiSnowTrial::BuildAllTenShovelPresets()
{
    ShovelPresets.Reset();
    ShovelPresets.SetNum(NumShovelPresets);

    const auto AddFracturedClump = [](FShovelPreset& P, FRandomStream& Rng, double LX, double LY,
        float BaseZ, const FVector& ClumpScale, float AppearT, float StartX, float StartY,
        float HopH, const FRotator& Roll, bool bWillBreak, float BreakT, int32 NumChildren)
    {
        FShovelPieceSlot C;
        C.Kind = ESnowPieceKind::Clump;
        C.RestPos = FVector(LX, LY, BaseZ + ClumpScale.Z * 0.44f);
        C.Scale = ClumpScale;
        C.RestRot = FRotator(Rng.FRandRange(-18.f, 18.f), Rng.FRandRange(0.f, 360.f), Rng.FRandRange(-18.f, 18.f));
        C.Seed = static_cast<uint32>(Rng.RandRange(100, 999999));
        C.AppearT = AppearT;
        C.SlideStartX = StartX;
        C.SlideStartY = StartY;
        C.HopHeight = HopH;
        C.RollAmount = Roll;
        C.BreakAtT = bWillBreak ? BreakT : -1.f;
        const int32 ParentIdx = P.Pieces.Add(C);

        if (bWillBreak)
        {
            for (int32 K = 0; K < NumChildren; ++K)
            {
                const double Ang = (2.0 * UE_PI * K / FMath::Max(1, NumChildren)) + Rng.FRandRange(-0.45, 0.45);
                const double Dist = Rng.FRandRange(1.6, 3.6);
                const double CX = FMath::Clamp(LX + FMath::Cos(Ang) * Dist, -32.2, -1.2);
                const double CY = FMath::Clamp(LY + FMath::Sin(Ang) * Dist, -16.2, 16.2);
                if (IsInsideShaftCollar(CX, CY))
                {
                    continue;
                }
                const double PSz = Rng.FRandRange(0.95, 1.75);
                FShovelPieceSlot Frag;
                Frag.Kind = (K == 0) ? ESnowPieceKind::Pebble : ESnowPieceKind::Crumb;
                Frag.Scale = FVector(PSz * Rng.FRandRange(0.85, 1.35), PSz * Rng.FRandRange(0.82, 1.28), PSz * Rng.FRandRange(0.55, 0.90));
                const float FragBedZ = P.bHasBaseBed
                    ? EvaluateBedHeightLocal(P.BedXMin, P.BedXMax, P.BedYMin, P.BedYMax, P.BedPeakHeight, P.BedCenterBiasY, P.BedRoughness, P.BedSeed, CX, CY)
                    : 0.f;
                Frag.RestPos = FVector(CX, CY, ScoopSurfaceZ(CX, CY) + FragBedZ + Frag.Scale.Z * 0.44f);
                Frag.RestRot = FRotator(Rng.FRandRange(-35.f, 35.f), Rng.FRandRange(0.f, 360.f), Rng.FRandRange(-35.f, 35.f));
                Frag.Seed = static_cast<uint32>(Rng.RandRange(100, 999999));
                Frag.AppearT = BreakT;
                Frag.FractureParentIdx = ParentIdx;
                Frag.FractureOffset = FVector(CX - LX, CY - LY, Rng.FRandRange(1.1, 2.5));
                Frag.RollAmount = FRotator(Rng.FRandRange(-180.f, 180.f), Rng.FRandRange(-160.f, 160.f), Rng.FRandRange(-180.f, 180.f));
                P.Pieces.Add(Frag);
            }
        }
    };

    const auto PopulatePieces = [&](FShovelPreset& P, int32 SeedVal,
        int32 NumClumps, int32 NumPebbles, int32 NumCrumbs,
        double XMin, double XMax, double YMin, double YMax,
        double ClumpMin, double ClumpMax, double ClumpFlatZ,
        double PebbleMin, double PebbleMax,
        double CrumbMin, double CrumbMax,
        int32 BreakingClumpsCount, float StartYShift, float HopScale, float RollScale)
    {
        FRandomStream Rng(SeedVal);
        const auto SurfaceAt = [&](double LX, double LY) -> float
        {
            const float BedZ = P.bHasBaseBed
                ? EvaluateBedHeightLocal(P.BedXMin, P.BedXMax, P.BedYMin, P.BedYMax,
                    P.BedPeakHeight, P.BedCenterBiasY, P.BedRoughness, P.BedSeed, LX, LY)
                : 0.f;
            return ScoopSurfaceZ(LX, LY) + BedZ;
        };

        // 1. Крупные и средние комья снега (часть из них трескается на камешки прямо во время анимации набора!).
        for (int32 I = 0; I < NumClumps; ++I)
        {
            double LX = 0.0, LY = 0.0;
            bool bValid = false;
            for (int32 Try = 0; Try < 12; ++Try)
            {
                LX = Rng.FRandRange(XMin + 1.5, XMax - 1.2);
                LY = Rng.FRandRange(YMin + 1.5, YMax - 1.5);
                if (!IsInsideShaftCollar(LX, LY))
                {
                    bValid = true;
                    break;
                }
            }
            if (!bValid) continue;

            const double Sz = Rng.FRandRange(ClumpMin, ClumpMax);
            const FVector Scale(
                Sz * Rng.FRandRange(0.84, 1.32),
                Sz * Rng.FRandRange(0.82, 1.28),
                Sz * ClumpFlatZ * Rng.FRandRange(0.75, 1.15));
            const float TNorm = static_cast<float>((XMax - LX) / FMath::Max(2.0, XMax - XMin));
            const float AppearT = FMath::Clamp(0.02f + TNorm * 0.34f + Rng.FRandRange(-0.04f, 0.06f), 0.0f, 0.45f);
            const float StartX = static_cast<float>(Rng.FRandRange(1.0, 4.5));
            const float StartY = static_cast<float>(FMath::Clamp(LY * 0.78 + StartYShift + Rng.FRandRange(-2.5, 2.5), -16.5, 16.5));
            const bool bBreaks = (I < BreakingClumpsCount);
            const float BreakT = Rng.FRandRange(0.46f, 0.72f);
            AddFracturedClump(P, Rng, LX, LY, SurfaceAt(LX, LY), Scale, AppearT, StartX, StartY,
                HopScale * Rng.FRandRange(0.85f, 1.55f),
                FRotator(RollScale * Rng.FRandRange(-160.f, -55.f), Rng.FRandRange(-55.f, 55.f), Rng.FRandRange(-65.f, 65.f)),
                bBreaks, BreakT, Rng.RandRange(3, 4));
        }

        // 2. Разноформенные снежные камешки (1.0-2.4 см — плотно заполняют пространство между комьями).
        for (int32 I = 0; I < NumPebbles; ++I)
        {
            const double LX = Rng.FRandRange(XMin, XMax);
            const double LY = Rng.FRandRange(YMin, YMax);
            if (IsInsideShaftCollar(LX, LY)) continue;

            const double Sz = Rng.FRandRange(PebbleMin, PebbleMax);
            FShovelPieceSlot S;
            S.Kind = ESnowPieceKind::Pebble;
            S.Scale = FVector(
                Sz * Rng.FRandRange(0.78, 1.38),
                Sz * Rng.FRandRange(0.76, 1.34),
                Sz * Rng.FRandRange(0.54, 0.92));
            S.RestPos = FVector(LX, LY, SurfaceAt(LX, LY) + S.Scale.Z * 0.44f + Rng.FRandRange(0.0f, 0.45f));
            S.RestRot = FRotator(Rng.FRandRange(-28.f, 28.f), Rng.FRandRange(0.f, 360.f), Rng.FRandRange(-28.f, 28.f));
            S.Seed = static_cast<uint32>(Rng.RandRange(100, 999999));
            const float TNorm = static_cast<float>((XMax - LX) / FMath::Max(2.0, XMax - XMin));
            S.AppearT = FMath::Clamp(0.03f + TNorm * 0.42f + Rng.FRandRange(-0.05f, 0.08f), 0.0f, 0.52f);
            S.SlideStartX = static_cast<float>(Rng.FRandRange(0.5, 4.0));
            S.SlideStartY = static_cast<float>(FMath::Clamp(LY * 0.85 + StartYShift + Rng.FRandRange(-3.0, 3.0), -16.8, 16.8));
            S.HopHeight = HopScale * Rng.FRandRange(0.7f, 1.8f);
            S.RollAmount = FRotator(RollScale * Rng.FRandRange(-260.f, -90.f), Rng.FRandRange(-90.f, 90.f), Rng.FRandRange(-110.f, 110.f));
            P.Pieces.Add(S);
        }

        // 3. Мелкая снежная крошка в щелях и по кромке.
        for (int32 I = 0; I < NumCrumbs; ++I)
        {
            const double LX = Rng.FRandRange(XMin, XMax);
            const double LY = Rng.FRandRange(YMin, YMax);
            if (IsInsideShaftCollar(LX, LY)) continue;

            const double Sz = Rng.FRandRange(CrumbMin, CrumbMax);
            FShovelPieceSlot S;
            S.Kind = ESnowPieceKind::Crumb;
            S.Scale = FVector(
                Sz * Rng.FRandRange(0.75, 1.40),
                Sz * Rng.FRandRange(0.75, 1.38),
                Sz * Rng.FRandRange(0.45, 0.82));
            S.RestPos = FVector(LX, LY, SurfaceAt(LX, LY) + S.Scale.Z * 0.36f);
            S.RestRot = FRotator(Rng.FRandRange(-35.f, 35.f), Rng.FRandRange(0.f, 360.f), Rng.FRandRange(-35.f, 35.f));
            S.Seed = static_cast<uint32>(Rng.RandRange(100, 999999));
            S.AppearT = Rng.FRandRange(0.05f, 0.56f);
            S.SlideStartX = static_cast<float>(Rng.FRandRange(0.5, 3.5));
            S.SlideStartY = static_cast<float>(FMath::Clamp(LY + StartYShift * 0.5f + Rng.FRandRange(-2.5, 2.5), -16.8, 16.8));
            S.HopHeight = HopScale * Rng.FRandRange(0.5f, 1.4f);
            S.RollAmount = FRotator(RollScale * Rng.FRandRange(-320.f, -120.f), Rng.FRandRange(-120.f, 120.f), Rng.FRandRange(-120.f, 120.f));
            P.Pieces.Add(S);
        }
    };

    // Налипшая по бортикам и задней кромке ковша живая снежная крошка и мелкие комочки (как на эталонном фото #2 с красной лопатой!).
    const auto AddRimCling = [](FShovelPreset& P, int32 SeedVal, int32 Count)
    {
        FRandomStream Rng(SeedVal);
        for (int32 I = 0; I < Count; ++I)
        {
            const int32 Zone = I % 3;
            double LX = 0.0, LY = 0.0;
            if (Zone == 0)
            {
                LX = Rng.FRandRange(-31.5, -2.5);
                LY = Rng.FRandRange(-17.4, -14.8);
            }
            else if (Zone == 1)
            {
                LX = Rng.FRandRange(-31.5, -2.5);
                LY = Rng.FRandRange(14.8, 17.4);
            }
            else
            {
                LX = Rng.FRandRange(-33.0, -27.5);
                LY = Rng.FRandRange(-16.5, 16.5);
                if (IsInsideShaftCollar(LX, LY)) continue;
            }
            const bool bPeb = (I % 3 == 0);
            const double Sz = bPeb ? Rng.FRandRange(0.95, 1.85) : Rng.FRandRange(0.50, 1.05);
            FShovelPieceSlot S;
            S.Kind = bPeb ? ESnowPieceKind::Pebble : ESnowPieceKind::Crumb;
            S.Scale = FVector(Sz * Rng.FRandRange(0.8, 1.4), Sz * Rng.FRandRange(0.75, 1.3), Sz * Rng.FRandRange(0.45, 0.85));
            S.RestPos = FVector(LX, LY, ScoopSurfaceZ(LX, LY) + S.Scale.Z * 0.36f + Rng.FRandRange(0.0f, 0.35f));
            S.RestRot = FRotator(Rng.FRandRange(-30.f, 30.f), Rng.FRandRange(0.f, 360.f), Rng.FRandRange(-30.f, 30.f));
            S.Seed = static_cast<uint32>(Rng.RandRange(100, 999999));
            S.AppearT = Rng.FRandRange(0.10f, 0.55f);
            S.SlideStartX = static_cast<float>(Rng.FRandRange(0.5, 3.0));
            S.SlideStartY = static_cast<float>(FMath::Clamp(LY * 0.85, -16.8, 16.8));
            S.HopHeight = Rng.FRandRange(0.4f, 1.1f);
            S.RollAmount = FRotator(Rng.FRandRange(-200.f, -80.f), Rng.FRandRange(-80.f, 80.f), Rng.FRandRange(-80.f, 80.f));
            P.Pieces.Add(S);
        }
    };

    // --- ПРЕСЕТ 0 (Light): Рваный передний навал у кромки с россыпью белых снежных камешков и крошки ---
    {
        FShovelPreset& P = ShovelPresets[0];
        P.Id = 0; P.Name = TEXT("LightFrontPebbles"); P.Tier = 0;
        P.bHasBaseBed = true; P.BedXMin = -13.5f; P.BedXMax = -0.8f; P.BedYMin = -14.8f; P.BedYMax = 14.8f;
        P.BedPeakHeight = 1.6f; P.BedCenterBiasY = 0.0f; P.BedRoughness = 0.85f; P.BedSeed = 109;
        PopulatePieces(P, 1101, 5, 36, 48, -14.5, -1.0, -15.2, 15.2, 1.8, 2.9, 0.62, 1.00, 2.05, 0.45, 0.95, 2, 0.f, 1.0f, 1.0f);
        AddRimCling(P, 1181, 16);
    }

    // --- ПРЕСЕТ 1 (Light): Расколотые бугристые куски наста у лезвия со слетевшими камешками (как на фото #2) ---
    {
        FShovelPreset& P = ShovelPresets[1];
        P.Id = 1; P.Name = TEXT("LightBrokenSlabs"); P.Tier = 0;
        P.bHasBaseBed = true; P.BedXMin = -17.5f; P.BedXMax = -1.0f; P.BedYMin = -13.0f; P.BedYMax = 12.0f;
        P.BedPeakHeight = 2.1f; P.BedCenterBiasY = -0.15f; P.BedRoughness = 0.92f; P.BedSeed = 127;
        PopulatePieces(P, 1207, 7, 28, 46, -18.5, -1.2, -14.8, 14.5, 2.6, 4.2, 0.52, 1.05, 2.15, 0.48, 0.98, 4, 0.f, 1.25f, 0.8f);
        AddRimCling(P, 1283, 20);
    }

    // --- ПРЕСЕТ 2 (Mid): Рыхлый рассыпчатый набор на 2/3 ковша — комья и обилие разнокалиберных снежных камешков ---
    {
        FShovelPreset& P = ShovelPresets[2];
        P.Id = 2; P.Name = TEXT("MidLooseGranular"); P.Tier = 1;
        P.bHasBaseBed = true; P.BedXMin = -24.5f; P.BedXMax = -0.8f; P.BedYMin = -16.0f; P.BedYMax = 16.0f;
        P.BedPeakHeight = 2.8f; P.BedCenterBiasY = 0.0f; P.BedRoughness = 0.88f; P.BedSeed = 211;
        PopulatePieces(P, 2103, 10, 68, 84, -25.0, -1.0, -16.4, 16.4, 2.2, 3.6, 0.66, 1.05, 2.25, 0.46, 1.02, 3, 0.f, 1.55f, 1.35f);
        AddRimCling(P, 2189, 22);
    }

    // --- ПРЕСЕТ 3 (Mid): Центральный бугристый гребень из крупных комьев с осыпающимися камешками по бокам ---
    {
        FShovelPreset& P = ShovelPresets[3];
        P.Id = 3; P.Name = TEXT("MidChunkySpine"); P.Tier = 1;
        P.bHasBaseBed = true; P.BedXMin = -26.5f; P.BedXMax = -1.2f; P.BedYMin = -13.0f; P.BedYMax = 13.0f;
        P.BedPeakHeight = 4.2f; P.BedCenterBiasY = 0.f; P.BedRoughness = 0.78f; P.BedSeed = 313;
        PopulatePieces(P, 2209, 13, 52, 64, -26.8, -1.2, -13.5, 13.5, 2.6, 4.4, 0.72, 1.15, 2.30, 0.50, 1.05, 4, 0.f, 1.8f, 1.0f);
        AddRimCling(P, 2291, 20);
    }

    // --- ПРЕСЕТ 4 (Mid): Диагональный рваный набор на ЛЕВУЮ половину + рассыпанные камешки и снег по кромке (эталон фото #2!) ---
    {
        FShovelPreset& P = ShovelPresets[4];
        P.Id = 4; P.Name = TEXT("MidLeftWedge"); P.Tier = 1;
        P.bHasBaseBed = true; P.BedXMin = -29.5f; P.BedXMax = -0.8f; P.BedYMin = -17.0f; P.BedYMax = 4.2f;
        P.BedPeakHeight = 4.8f; P.BedCenterBiasY = -0.58f; P.BedRoughness = 0.82f; P.BedSeed = 419;
        PopulatePieces(P, 2311, 13, 56, 62, -29.0, -1.0, -16.5, 4.5, 2.4, 4.3, 0.70, 1.08, 2.25, 0.48, 1.00, 4, -5.5f, 1.4f, 1.1f);
        // Несколько комков и камешков, рассыпавшихся через рваный край на более свободную правую часть (как на фото #2!).
        PopulatePieces(P, 2357, 2, 14, 24, -18.0, -1.5, 2.0, 14.5, 1.8, 2.7, 0.60, 0.95, 1.85, 0.45, 0.90, 1, -3.0f, 1.1f, 1.2f);
        AddRimCling(P, 2393, 28);
    }

    // --- ПРЕСЕТ 5 (Mid): Зеркальный органический рваный навал на ПРАВУЮ сторону ковша ---
    {
        FShovelPreset& P = ShovelPresets[5];
        P.Id = 5; P.Name = TEXT("MidRightWedge"); P.Tier = 1;
        P.bHasBaseBed = true; P.BedXMin = -29.5f; P.BedXMax = -0.8f; P.BedYMin = -4.2f; P.BedYMax = 17.0f;
        P.BedPeakHeight = 4.8f; P.BedCenterBiasY = 0.58f; P.BedRoughness = 0.82f; P.BedSeed = 521;
        PopulatePieces(P, 2417, 13, 56, 62, -29.0, -1.0, -4.5, 16.5, 2.4, 4.3, 0.70, 1.08, 2.25, 0.48, 1.00, 4, 5.5f, 1.4f, 1.1f);
        PopulatePieces(P, 2459, 2, 14, 24, -18.0, -1.5, -14.5, -2.0, 1.8, 2.7, 0.60, 0.95, 1.85, 0.45, 0.90, 1, 3.0f, 1.1f, 1.2f);
        AddRimCling(P, 2497, 28);
    }

    // --- ПРЕСЕТ 6 (Heavy): Плотный живой набор на 3/4 ковша от борта до борта — бугристые комья, камешки и крошка ---
    {
        FShovelPreset& P = ShovelPresets[6];
        P.Id = 6; P.Name = TEXT("HeavyMixedClods"); P.Tier = 2;
        P.bHasBaseBed = true; P.BedXMin = -31.8f; P.BedXMax = -0.6f; P.BedYMin = -17.0f; P.BedYMax = 17.0f;
        P.BedPeakHeight = 6.6f; P.BedCenterBiasY = 0.05f; P.BedRoughness = 0.84f; P.BedSeed = 631;
        PopulatePieces(P, 3107, 19, 78, 86, -31.2, -0.8, -16.8, 16.8, 2.7, 4.8, 0.74, 1.15, 2.45, 0.48, 1.05, 5, 0.f, 1.65f, 1.15f);
        AddRimCling(P, 3187, 24);
    }

    // --- ПРЕСЕТ 7 (Heavy): Высокий забитый назад вал у задней стенки со скатывающимися вперёд камешками ---
    {
        FShovelPreset& P = ShovelPresets[7];
        P.Id = 7; P.Name = TEXT("HeavyRearDrift"); P.Tier = 2;
        P.bHasBaseBed = true; P.BedXMin = -33.2f; P.BedXMax = -3.8f; P.BedYMin = -17.0f; P.BedYMax = 17.0f;
        P.BedPeakHeight = 8.4f; P.BedCenterBiasY = -0.08f; P.BedRoughness = 0.86f; P.BedSeed = 739;
        PopulatePieces(P, 3217, 18, 78, 86, -32.6, -3.5, -16.6, 16.6, 2.8, 5.0, 0.78, 1.12, 2.40, 0.48, 1.05, 5, 0.f, 2.1f, 1.4f);
        AddRimCling(P, 3299, 24);
    }

    // --- ПРЕСЕТ 8 (Full): Полный пышный комковатый ковш с лёгким переливом через кромку (эталон фото #1 с синей лопатой!) ---
    {
        FShovelPreset& P = ShovelPresets[8];
        P.Id = 8; P.Name = TEXT("FullPackedMound"); P.Tier = 3;
        P.bHasBaseBed = true; P.BedXMin = -33.5f; P.BedXMax = 0.8f; P.BedYMin = -17.6f; P.BedYMax = 17.6f;
        P.BedPeakHeight = 9.8f; P.BedCenterBiasY = 0.0f; P.BedRoughness = 0.88f; P.BedSeed = 853;
        PopulatePieces(P, 4111, 24, 92, 110, -32.8, 0.3, -17.2, 17.2, 3.0, 5.3, 0.78, 1.18, 2.50, 0.50, 1.08, 6, 0.f, 1.9f, 1.1f);
        AddRimCling(P, 4199, 28);
    }

    // --- ПРЕСЕТ 9 (Full): Полный рыхлый переливающийся ковш — море снежных камешков, мягких комьев и крошки по краям ---
    {
        FShovelPreset& P = ShovelPresets[9];
        P.Id = 9; P.Name = TEXT("FullLooseOverflow"); P.Tier = 3;
        P.bHasBaseBed = true; P.BedXMin = -33.5f; P.BedXMax = 1.0f; P.BedYMin = -17.8f; P.BedYMax = 17.8f;
        P.BedPeakHeight = 8.4f; P.BedCenterBiasY = -0.12f; P.BedRoughness = 0.92f; P.BedSeed = 967;
        PopulatePieces(P, 4219, 20, 106, 122, -32.8, 0.4, -17.4, 17.4, 2.6, 4.6, 0.72, 1.10, 2.45, 0.48, 1.05, 6, -1.5f, 2.0f, 1.45f);
        AddRimCling(P, 4297, 28);
    }
}

void APereulkiSnowTrial::ResetScoopPresetCycle()
{
    ++ScoopCycleIndex;
    ActivePresetIndex = -1;
    SmoothFillRatio = 0.f;
    ScoopLeftCutAccum = 0.0;
    ScoopRightCutAccum = 0.0;
    ScoopVigorAccum = 0.f;
    ScoopSampleCount = 0;
    LightTierChoice = -1;
    MidTierChoice = -1;
    HeavyTierChoice = -1;
    FullTierChoice = -1;
    ScoopAnimProgress = 1.f;
}

void APereulkiSnowTrial::UpdatePresetSelection(float FillRatio, float ForwardSpeedCmPerSec, double SweptVol)
{
    if (FillRatio < 0.025f)
    {
        ActivePresetIndex = -1;
        return;
    }

    if (SweptVol > 10.0)
    {
        ScoopVigorAccum += ForwardSpeedCmPerSec;
        ++ScoopSampleCount;
    }

    const float AvgSpeed = ScoopSampleCount > 0 ? (ScoopVigorAccum / ScoopSampleCount) : ForwardSpeedCmPerSec;
    const double TotalLR = ScoopLeftCutAccum + ScoopRightCutAccum;
    const double LeftFrac = TotalLR > 20.0 ? (ScoopLeftCutAccum / TotalLR) : 0.5;

    // Определяем уровень заполнения с гистерезисом (никакого случайного мигания!).
    const int32 CurTier = ActivePresetIndex >= 0 ? ShovelPresets[ActivePresetIndex].Tier : -1;
    int32 DesiredTier = 0;
    if (FillRatio >= 0.85f || (CurTier == 3 && FillRatio >= 0.81f))
    {
        DesiredTier = 3;
    }
    else if (FillRatio >= 0.58f || (CurTier == 2 && FillRatio >= 0.54f))
    {
        DesiredTier = 2;
    }
    else if (FillRatio >= 0.27f || (CurTier == 1 && FillRatio >= 0.23f))
    {
        DesiredTier = 1;
    }
    else
    {
        DesiredTier = 0;
    }

    int32 DesiredPreset = ActivePresetIndex;
    if (DesiredTier == 0)
    {
        if (LightTierChoice < 0)
        {
            LightTierChoice = (AvgSpeed > 115.f || (ScoopCycleIndex % 2 == 1)) ? 1 : 0;
        }
        DesiredPreset = LightTierChoice;
    }
    else if (DesiredTier == 1)
    {
        if (MidTierChoice < 0)
        {
            if (LeftFrac > 0.56)
            {
                MidTierChoice = 4;
            }
            else if (LeftFrac < 0.44)
            {
                MidTierChoice = 5;
            }
            else
            {
                MidTierChoice = (AvgSpeed > 118.f || (ScoopCycleIndex % 2 == 1)) ? 3 : 2;
            }
        }
        DesiredPreset = MidTierChoice;
    }
    else if (DesiredTier == 2)
    {
        if (HeavyTierChoice < 0)
        {
            HeavyTierChoice = (AvgSpeed > 122.f || (ScoopCycleIndex % 2 == 1)) ? 7 : 6;
        }
        DesiredPreset = HeavyTierChoice;
    }
    else
    {
        if (FullTierChoice < 0)
        {
            FullTierChoice = (AvgSpeed < 118.f && (ScoopCycleIndex % 2 == 1)) ? 9 : 8;
        }
        DesiredPreset = FullTierChoice;
    }

    if (DesiredPreset != ActivePresetIndex)
    {
        const bool bFirstBite = (ActivePresetIndex < 0);
        ActivePresetIndex = DesiredPreset;
        // При первом заходе снег плавно въезжает с нуля; при росте заполнения не сбрасываем уже набранный снег — продолжаем плавный накат!
        ScoopAnimProgress = bFirstBite ? 0.14f : FMath::Max(ScoopAnimProgress * 0.78f, 0.58f);
    }
    else if (SweptVol > 160.0 && ScoopAnimProgress > 0.90f)
    {
        // При доборе новой порции снега в тот же уровень — мягкий новый импульс заезда снега.
        ScoopAnimProgress = 0.72f;
    }
}

bool APereulkiSnowTrial::BuildLayers()
{
    FloorSamples.Init(TNumericLimits<float>::Lowest(), FloorColumns * FloorRows);
    int32 ValidSamples = 0;
    for (int32 Y = 0; Y < FloorRows; ++Y)
    {
        for (int32 X = 0; X < FloorColumns; ++X)
        {
            const FVector2D Site = SurfaceMin + FVector2D(
                SurfaceSize.X * X / (FloorColumns - 1),
                SurfaceSize.Y * Y / (FloorRows - 1));
            if (IsOnSteps(Site.X, Site.Y))
            {
                continue;
            }
            FVector Foot;
            if (FindFloor(Site, Foot))
            {
                FloorSamples[Y * FloorColumns + X] = static_cast<float>(Foot.Z);
                ++ValidSamples;
            }
        }
    }
    if (ValidSamples < FloorColumns * FloorRows / 2)
    {
        UE_LOG(LogTemp, Error, TEXT("Уборка снега у дома №5: недостаточно опорных точек дорожки (%d)."), ValidSamples);
        return false;
    }

    for (int32 Pass = 0; Pass < 6; ++Pass)
    {
        TArray<float> Next = FloorSamples;
        for (int32 Y = 0; Y < FloorRows; ++Y)
        {
            for (int32 X = 0; X < FloorColumns; ++X)
            {
                const int32 I = Y * FloorColumns + X;
                if (FloorSamples[I] > -100.f)
                {
                    continue;
                }
                float Sum = 0.f;
                int32 Count = 0;
                for (const FIntPoint& D : { FIntPoint(1,0), FIntPoint(-1,0), FIntPoint(0,1), FIntPoint(0,-1) })
                {
                    const int32 NX = X + D.X;
                    const int32 NY = Y + D.Y;
                    if (NX >= 0 && NX < FloorColumns && NY >= 0 && NY < FloorRows)
                    {
                        const float V = FloorSamples[NY * FloorColumns + NX];
                        if (V > -100.f)
                        {
                            Sum += V;
                            ++Count;
                        }
                    }
                }
                if (Count > 0)
                {
                    Next[I] = Sum / Count;
                }
            }
        }
        FloorSamples = MoveTemp(Next);
    }

    {
        TArray<float> Bridged = FloorSamples;
        for (int32 Y = 1; Y + 1 < FloorRows; ++Y)
        {
            const double Wy = SurfaceMin.Y + SurfaceSize.Y * Y / (FloorRows - 1);
            if (Wy > 960.0)
            {
                continue;
            }
            for (int32 X = 1; X + 1 < FloorColumns; ++X)
            {
                const int32 I = Y * FloorColumns + X;
                const float NeighborMax = FMath::Max(
                    FMath::Max(FloorSamples[I - 1], FloorSamples[I + 1]),
                    FMath::Max(FloorSamples[I - FloorColumns], FloorSamples[I + FloorColumns]));
                if (NeighborMax - FloorSamples[I] > 4.5f)
                {
                    Bridged[I] = NeighborMax;
                }
            }
        }
        FloorSamples = MoveTemp(Bridged);
    }

    const int32 Count = Columns * Rows;
    GroundHeights.SetNumUninitialized(Count);
    CrustHeights.SetNumUninitialized(Count);
    CrustFootprintIndent.Init(0.f, Count);
    InitialSnow.SetNumUninitialized(Count);
    SnowHeight.SetNumUninitialized(Count);
    MarginBlend.SetNumUninitialized(Count);
    ClearableMask.SetNumZeroed(Count);
    Vertices.SetNumUninitialized(Count);
    Normals.Init(FVector::UpVector, Count);
    SnowUVs.SetNumUninitialized(Count);
    VertexColors.Init(FLinearColor(1.f, 1.f, 0.f, 1.f), Count);

    InitialClearableVolume = 0.0;
    InitialTotalVolume = 0.0;
    const double CellArea = Spacing * Spacing;

    // 16 разноразмерных локальных снежных бугров и мягких ложбин (без повторяющегося регулярного узора!).
    struct FSnowFeature
    {
        double X;
        double Y;
        double RX;
        double RY;
        double CosA;
        double SinA;
        double Height;
    };
    TArray<FSnowFeature> Features;
    {
        FRandomStream FRng(50517);
        for (int32 K = 0; K < 18; ++K)
        {
            const double Angle = FRng.FRandRange(0.0, UE_PI);
            const double RMain = (K < 5) ? FRng.FRandRange(58.0, 96.0)
                : (K < 12 ? FRng.FRandRange(30.0, 56.0) : FRng.FRandRange(16.0, 29.0));
            const double RCross = RMain * FRng.FRandRange(0.55, 1.25);
            const bool bDip = (K % 4 == 2);
            const double Amp = bDip
                ? -FRng.FRandRange(1.2, 2.5)
                : ((K < 5) ? FRng.FRandRange(2.4, 4.4) : FRng.FRandRange(1.3, 3.1));
            Features.Add({
                FRng.FRandRange(1105.0, 1495.0),
                FRng.FRandRange(792.0, 1122.0),
                RMain, RCross, FMath::Cos(Angle), FMath::Sin(Angle), Amp
            });
        }
    }

    for (int32 Y = 0; Y < Rows; ++Y)
    {
        const double Ly = Y * Spacing;
        const double Wy = SurfaceMin.Y + Ly;
        for (int32 X = 0; X < Columns; ++X)
        {
            const double Lx = X * Spacing;
            const double Wx = SurfaceMin.X + Lx;
            const int32 I = Y * Columns + X;

            SnowUVs[I] = FVector2D(static_cast<float>(Wx / 147.0), static_cast<float>(Wy / 147.0));

            const float Ground = GroundAt(FVector2D(Wx, Wy));
            GroundHeights[I] = Ground;
            CrustHeights[I] = Ground + CrustOffsetZ;

            const double Zone = ClearableZoneMask(Wx, Wy);
            const bool bClearable = IsInsideClearable(Wx, Wy);
            ClearableMask[I] = bClearable ? 1 : 0;

            const double EdgeDist = FMath::Min(
                FMath::Min(Lx, SurfaceSize.X - Lx),
                FMath::Min(Ly, SurfaceSize.Y - Ly));
            const float PerimeterFade = static_cast<float>(Smooth01(EdgeDist / 44.0));
            MarginBlend[I] = PerimeterFade;

            const double Shelter = House5PortalShelter(Wx, Wy);

            // Неповторяющийся живой рельеф настоящего снега:
            // 1) Доменное искажение координат (убирает любые регулярные «волны» и сетки).
            const double WarpX = 34.0 * FMath::PerlinNoise2D(FVector2D(Wx, Wy) / 155.0 + FVector2D(3.1, -6.2))
                + 14.0 * FMath::PerlinNoise2D(FVector2D(Wx, Wy) / 72.0 + FVector2D(-8.4, 2.7));
            const double WarpY = 34.0 * FMath::PerlinNoise2D(FVector2D(Wx, Wy) / 155.0 + FVector2D(-4.9, 5.5))
                + 14.0 * FMath::PerlinNoise2D(FVector2D(Wx, Wy) / 72.0 + FVector2D(6.3, -3.9));
            const double UX = Wx + WarpX;
            const double UY = Wy + WarpY;
            // Повёрнутая система координат (~33°) для разрыва любых осевых повторений.
            const double RX = UX * 0.8387 - UY * 0.5446;
            const double RY = UX * 0.5446 + UY * 0.8387;

            // 2) Широкие асимметричные надувы (130-240 см) + локальные бугры/ямки разного размера.
            const double BroadDrift = 2.45 * FMath::PerlinNoise2D(FVector2D(RX, RY) / 210.0 + FVector2D(1.4, -2.8))
                + 1.55 * FMath::PerlinNoise2D(FVector2D(UX * 0.65, UY * 1.15) / 125.0 + FVector2D(-3.6, 4.1));
            double LocalHumps = 0.0;
            for (const FSnowFeature& F : Features)
            {
                const double Dx = Wx - F.X;
                const double Dy = Wy - F.Y;
                const double LXf = (Dx * F.CosA + Dy * F.SinA) / F.RX;
                const double LYf = (-Dx * F.SinA + Dy * F.CosA) / F.RY;
                const double R2 = LXf * LXf + LYf * LYf;
                if (R2 < 1.0)
                {
                    const double Falloff = Smooth01(1.0 - FMath::Sqrt(R2));
                    LocalHumps += F.Height * Falloff;
                }
            }

            // 3) Средние и мелкие разнородные снежные неровности (без монотонного шага).
            const double Med1 = 1.0 - FMath::Abs(FMath::PerlinNoise2D(FVector2D(RX, RY) / 62.0 + FVector2D(4.2, -1.7)));
            const double Med2 = FMath::PerlinNoise2D(FVector2D(UX, UY) / 31.0 + FVector2D(-7.1, 6.4));
            const double FineClumps = 1.35 * FMath::PerlinNoise2D(FVector2D(RX, RY) / 14.5 + FVector2D(8.3, 2.2))
                + 0.72 * FMath::PerlinNoise2D(FVector2D(UX, UY) / 7.2 + FVector2D(-2.4, -5.8));

            const double ZoneNoise = 0.14 * FMath::PerlinNoise2D(FVector2D(Wx, Wy) / 65.0 + FVector2D(1.9, 3.3));
            const double ClumpZone = Smooth01((Zone + ZoneNoise - 0.22) / 0.78);
            const double NaturalDepth = FMath::Clamp(7.8 + BroadDrift + LocalHumps + (Med1 * Med1) * 2.4 + Med2 * 1.65 + FineClumps, 5.2, 16.2);
            const double OpenDepth = FMath::Lerp(9.6, NaturalDepth, ClumpZone);
            const double ShelterDepth = 2.4;
            double Depth = FMath::Lerp(OpenDepth, ShelterDepth, Shelter);

            if (IsOnSteps(Wx, Wy))
            {
                Depth = 0.0;
            }
            else if (Zone < 0.999)
            {
                const double MarginBase = FMath::Lerp(9.6, Depth, Zone);
                Depth = MarginBase * PerimeterFade;
            }

            InitialSnow[I] = static_cast<float>(FMath::Max(0.0, Depth));
            SnowHeight[I] = InitialSnow[I];
            InitialTotalVolume += SnowHeight[I] * CellArea;
            if (bClearable)
            {
                InitialClearableVolume += SnowHeight[I] * CellArea;
            }
        }
    }
    ClearableRemainingVolume = InitialClearableVolume;

    // 1. Плотный белый наст двора под дорожкой (чистый Snow 004, строго внутри зоны дорожки — не вылезает серым краем снаружи!).
    CrustX0 = FMath::Max(0, FMath::FloorToInt((ClearMin.X - 10.0 - SurfaceMin.X) / Spacing));
    CrustX1 = FMath::Min(Columns - 1, FMath::CeilToInt((ClearMax.X + 10.0 - SurfaceMin.X) / Spacing));
    CrustY0 = FMath::Max(0, FMath::FloorToInt((ClearMin.Y - 6.0 - SurfaceMin.Y) / Spacing));
    CrustY1 = FMath::Min(Rows - 1, FMath::CeilToInt((ClearMax.Y + 10.0 - SurfaceMin.Y) / Spacing));
    const int32 CW = CrustX1 - CrustX0 + 1;
    const int32 CH = CrustY1 - CrustY0 + 1;
    CrustVerts.SetNumUninitialized(CW * CH);
    CrustNormals.Init(FVector::UpVector, CW * CH);
    CrustUVs.SetNumUninitialized(CW * CH);
    CrustColors.SetNumUninitialized(CW * CH);
    CrustIndices.Reset((CW - 1) * (CH - 1) * 6);
    for (int32 Y = 0; Y + 1 < CH; ++Y)
    {
        for (int32 X = 0; X + 1 < CW; ++X)
        {
            const int32 A = Y * CW + X;
            const int32 B = A + 1;
            const int32 C = A + CW;
            const int32 D = C + 1;
            CrustIndices.Append({ A, C, B, B, C, D });
        }
    }

    CrustLayer = NewObject<UProceduralMeshComponent>(this, TEXT("House5CrustLayer"));
    AddInstanceComponent(CrustLayer);
    CrustLayer->SetupAttachment(GetRootComponent());
    ConfigureVisual(*CrustLayer);
    CrustLayer->SetMaterial(0, CrustSnowMID);
    CrustLayer->SetCullDistance(3200);
    CrustLayer->RegisterComponent();
    CrustLayer->SetWorldLocation(FVector(SurfaceMin, 0.0));
    bCrustCreated = false;
    UpdateCrustGeometry();

    // 2. Чёткий слой свежего снега Snow 004 на дорожке дома №5 и боковом сугробе.
    SnowIndices.Reset((Columns - 1) * (Rows - 1) * 6);
    for (int32 Y = 0; Y + 1 < Rows; ++Y)
    {
        for (int32 X = 0; X + 1 < Columns; ++X)
        {
            const int32 A = Y * Columns + X;
            const int32 B = A + 1;
            const int32 C = A + Columns;
            const int32 D = C + 1;
            SnowIndices.Append({ A, C, B, B, C, D });
        }
    }

    SnowLayer = NewObject<UProceduralMeshComponent>(this, TEXT("House5FreshSnowLayer"));
    AddInstanceComponent(SnowLayer);
    SnowLayer->SetupAttachment(GetRootComponent());
    ConfigureVisual(*SnowLayer);
    SnowLayer->SetMaterial(0, WalkwaySnowMID);
    SnowLayer->SetCullDistance(3600);
    SnowLayer->RegisterComponent();
    SnowLayer->SetWorldLocation(FVector(SurfaceMin, 0.0));
    bLayerCreated = false;
    UpdateSnowGeometry();

    // 3. Общий батч живых гранёных комьев, камешков и крошки (осыпание краёв, бросок, боковая куча).
    ParticleLayer = NewObject<UProceduralMeshComponent>(this, TEXT("House5SnowParticles"));
    AddInstanceComponent(ParticleLayer);
    ParticleLayer->SetupAttachment(GetRootComponent());
    ConfigureVisual(*ParticleLayer);
    ParticleLayer->SetMaterial(0, ChunkSnowMID);
    ParticleLayer->SetCullDistance(3200);
    ParticleLayer->SetBoundsScale(4.0f);
    ParticleLayer->RegisterComponent();
    ParticleLayer->SetWorldLocation(FVector::ZeroVector);

    return true;
}

float APereulkiSnowTrial::GroundAt(const FVector2D& Site) const
{
    const FVector2D UV = (Site - SurfaceMin) / SurfaceSize;
    const double X = FMath::Clamp(UV.X, 0.0, 1.0) * (FloorColumns - 1);
    const double Y = FMath::Clamp(UV.Y, 0.0, 1.0) * (FloorRows - 1);
    const int32 Col = FMath::Min(FMath::FloorToInt(X), FloorColumns - 2);
    const int32 Row = FMath::Min(FMath::FloorToInt(Y), FloorRows - 2);
    const int32 I = Row * FloorColumns + Col;
    const float A = FMath::Lerp(FloorSamples[I], FloorSamples[I + 1], static_cast<float>(X - Col));
    const float B = FMath::Lerp(FloorSamples[I + FloorColumns], FloorSamples[I + FloorColumns + 1],
        static_cast<float>(X - Col));
    return FMath::Lerp(A, B, static_cast<float>(Y - Row));
}

float APereulkiSnowTrial::SnowSurfaceZAt(const FVector2D& Site, FVector2D* OutSlope) const
{
    const double GX = FMath::Clamp((Site.X - SurfaceMin.X) / Spacing, 0.0, static_cast<double>(Columns - 1));
    const double GY = FMath::Clamp((Site.Y - SurfaceMin.Y) / Spacing, 0.0, static_cast<double>(Rows - 1));
    const int32 X0 = FMath::Min(FMath::FloorToInt(GX), Columns - 2);
    const int32 Y0 = FMath::Min(FMath::FloorToInt(GY), Rows - 2);
    const float FX = static_cast<float>(GX - X0);
    const float FY = static_cast<float>(GY - Y0);

    const auto At = [this](int32 X, int32 Y) -> float
    {
        const int32 I = Y * Columns + X;
        return CrustHeights[I] + FMath::Max(0.f, SnowHeight[I]);
    };
    const float Z00 = At(X0, Y0);
    const float Z10 = At(X0 + 1, Y0);
    const float Z01 = At(X0, Y0 + 1);
    const float Z11 = At(X0 + 1, Y0 + 1);
    if (OutSlope)
    {
        const float DZdX = FMath::Lerp(Z10 - Z00, Z11 - Z01, FY) / static_cast<float>(Spacing);
        const float DZdY = FMath::Lerp(Z01 - Z00, Z11 - Z10, FX) / static_cast<float>(Spacing);
        *OutSlope = FVector2D(DZdX, DZdY);
    }
    return FMath::Lerp(FMath::Lerp(Z00, Z10, FX), FMath::Lerp(Z01, Z11, FX), FY);
}

FTransform APereulkiSnowTrial::ComputeShovelTransform(const FVector& Eye, const FRotator& View,
    bool bPushingIntoSnow, bool bLoweringBlade) const
{
    const FVector Forward2D = FVector(View.Vector().X, View.Vector().Y, 0.0).GetSafeNormal();
    const FVector Right2D = FRotationMatrix(FRotator(0, View.Yaw, 0)).GetUnitAxis(EAxis::Y);
    const float LiftAlpha = static_cast<float>(Smooth01(ManualLift));
    const float EngageAlpha = static_cast<float>(Smooth01(BladeEngageAlpha));

    // ЕДИНЫЙ ИСТОЧНИК ПРАВДЫ: визуальная кромка X=0 == реальный хитбокс; естественная близость ковша без рыбьего глаза и без рывков!
    const double EffortLunge = (bPushingIntoSnow && CurrentPushEffort > 0.01f)
        ? (0.40 * PushBiteRecoil + 0.18 * FMath::Sin(EffortPhase * 1.05f) * CurrentPushEffort)
        : 0.0;
    const double ForwardReach = 132.0 + EffortLunge;
    const FVector2D TipXY(Eye.X + Forward2D.X * ForwardReach, Eye.Y + Forward2D.Y * ForwardReach);
    const FVector2D RearPanXY(TipXY.X - Forward2D.X * 32.0, TipXY.Y - Forward2D.Y * 32.0);
    const float BaseGroundZ = GroundAt(TipXY) + CrustOffsetZ;
    const float RearGroundZ = GroundAt(RearPanXY) + CrustOffsetZ;
    const float SnowTopZ = FMath::Max(SnowSurfaceZAt(TipXY), SnowSurfaceZAt(RearPanXY));

    const double IdleZ = FMath::Max3(BaseGroundZ + 17.5f, RearGroundZ + 17.5f, SnowTopZ + 14.5f);
    const double CutZ = BaseGroundZ + 0.5;
    // Плавное опускание лезвия в снег вместо мгновенного перескока!
    const double LowZ = FMath::Lerp(IdleZ, CutZ, EngageAlpha);
    const FVector LowTip(TipXY.X, TipXY.Y, LowZ);

    // Поднятый ковш — на естественном уровне пояса/низа груди (черенок уходит вниз, в поле зрения открыт весь полный ковш с комьями!).
    const FVector LiftTip = Eye + Forward2D * 108.0 - Right2D * (6.0 * LiftAlpha) - FVector(0.0, 0.0, 62.0);
    FVector Tip = FMath::Lerp(LowTip, LiftTip, LiftAlpha);

    if (bPushingIntoSnow && CurrentPushEffort > 0.01f)
    {
        Tip += Right2D * (0.45 * FMath::Sin(EffortPhase * 1.45f) * CurrentPushEffort);
        Tip.Z += 0.30 * FMath::Sin(EffortPhase * 1.20f) * CurrentPushEffort;
    }

    float ThrowArc = 0.f;
    if (TossTimer < TossDuration)
    {
        const float P = FMath::Clamp(TossTimer / TossDuration, 0.f, 1.f);
        ThrowArc = FMath::Sin(P * UE_PI);
        Tip = FMath::Lerp(Tip, LiftTip, 0.92f)
            - Right2D * (44.0 * ThrowArc)
            + Forward2D * (12.0 * ThrowArc)
            + FVector(0.0, 0.0, 20.0 * ThrowArc);
    }

    FRotator ShovelRot(0.f, View.Yaw, 0.f);
    const float IdlePitch = FMath::Lerp(5.5f, 14.0f, LiftAlpha);
    const float BitePitch = -2.2f - 2.1f * PushBiteRecoil + (bPushingIntoSnow ? (0.55f * FMath::Sin(EffortPhase * 1.2f) * CurrentPushEffort) : 0.f);
    ShovelRot.Pitch = FMath::Lerp(IdlePitch, BitePitch, EngageAlpha * (1.f - LiftAlpha));
    if (bPushingIntoSnow && CurrentPushEffort > 0.01f)
    {
        ShovelRot.Roll += 1.25f * FMath::Sin(EffortPhase * 1.4f) * CurrentPushEffort;
        ShovelRot.Yaw += 0.65f * FMath::Cos(EffortPhase * 1.15f) * CurrentPushEffort;
    }
    if (ThrowArc > 0.001f)
    {
        ShovelRot.Yaw -= 26.f * ThrowArc;
        ShovelRot.Roll -= 54.f * ThrowArc;
        ShovelRot.Pitch += 12.f * ThrowArc;
    }

    return FTransform(ShovelRot, Tip, FVector::OneVector);
}

float APereulkiSnowTrial::MeasureSnowAtRealBladeLip(const FTransform& ShovelXform, float& OutMaxTopZ) const
{
    // Проверяем снег СТРОГО вдоль реальной металлической кромки ковша (X=0.0 и прилегающая стенка среза X=+2.2 см, без «опережения»!).
    OutMaxTopZ = -10000.f;
    double SumH = 0.0;
    int32 Count = 0;
    for (int32 K = -3; K <= 3; ++K)
    {
        const double LY = K * (17.5 / 3.0);
        float LipH = 0.f;
        bool bValid = false;
        for (const double ProbeX : { 0.0, 2.2 })
        {
            const FVector EdgeWorld = ShovelXform.TransformPosition(FVector(ProbeX, LY, 0.5));
            if (!IsInsideClearable(EdgeWorld.X, EdgeWorld.Y))
            {
                continue;
            }
            const int32 GX = FMath::Clamp(FMath::RoundToInt((EdgeWorld.X - SurfaceMin.X) / Spacing), 0, Columns - 1);
            const int32 GY = FMath::Clamp(FMath::RoundToInt((EdgeWorld.Y - SurfaceMin.Y) / Spacing), 0, Rows - 1);
            const int32 I = GY * Columns + GX;
            const float H = SnowHeight[I];
            const float TopZ = CrustHeights[I] + H;
            OutMaxTopZ = FMath::Max(OutMaxTopZ, TopZ);
            LipH = FMath::Max(LipH, H);
            bValid = true;
        }
        if (bValid)
        {
            SumH += LipH;
            ++Count;
        }
    }
    return Count > 0 ? static_cast<float>(SumH / Count) : 0.f;
}

void APereulkiSnowTrial::SpawnParticle(const FVector& Origin, const FVector& Velocity, double Volume,
    float VisualSizeCm, ESnowPieceKind Kind, bool bCanFracture, EParticleState InitialState)
{
    if (Volume <= 4.0)
    {
        return;
    }

    if (Particles.Num() >= MaxActiveParticles)
    {
        int32 OldestPile = INDEX_NONE;
        float BestAge = -1.f;
        for (int32 I = 0; I < Particles.Num(); ++I)
        {
            if (Particles[I].State == EParticleState::RestingInPile && Particles[I].RestAge > BestAge)
            {
                BestAge = Particles[I].RestAge;
                OldestPile = I;
            }
        }
        const int32 EvictIdx = OldestPile != INDEX_NONE ? OldestPile : 0;
        CompactParticleToHeightfield(Particles[EvictIdx]);
        Particles.RemoveAtSwap(EvictIdx);
    }

    FRandomStream Rng(static_cast<int32>(++ParticleRngCounter * 1664525u + 1013904223u));
    FSnowParticle P;
    P.Seed = ParticleRngCounter;
    P.Volume = Volume;
    P.Position = Origin;
    P.Velocity = Velocity;
    P.Kind = Kind;
    P.bCanFracture = bCanFracture;
    P.State = InitialState;
    P.Rotation = FRotator(Rng.FRandRange(0.f, 360.f), Rng.FRandRange(0.f, 360.f), Rng.FRandRange(0.f, 360.f));
    P.AngularVel = FRotator(Rng.FRandRange(-420.f, 420.f), Rng.FRandRange(-400.f, 400.f), Rng.FRandRange(-420.f, 420.f));

    const double R = FMath::Clamp(static_cast<double>(VisualSizeCm), 0.48, 5.2);
    const double SX = R * Rng.FRandRange(0.78, 1.38);
    const double SY = R * Rng.FRandRange(0.76, 1.34);
    const double SZ = R * (Kind == ESnowPieceKind::Clump ? Rng.FRandRange(0.55, 0.88) : Rng.FRandRange(0.48, 0.84));
    P.Scale = FVector(SX, SY, SZ);
    P.Radius = static_cast<float>(FMath::Max3(SX, SY, SZ));
    Particles.Add(P);
    ++ParticlesSpawnedTotal;
}

void APereulkiSnowTrial::SpawnEdgeCrumble(const FVector2D& WallWorldXY, const FVector2D& InwardDir2D,
    const FVector2D& ForwardDir2D, float WallTopZ, double CrumbleVol)
{
    if (CrumbleVol <= 12.0)
    {
        return;
    }
    FRandomStream Rng(static_cast<int32>((++ParticleRngCounter + 71u) * 2654435761u));
    const int32 MaxByVol = FMath::Max(1, FMath::FloorToInt(CrumbleVol / 22.0));
    const int32 NumPieces = FMath::Clamp(FMath::Min(MaxByVol, FMath::RoundToInt(CrumbleVol / 75.0)), 1, 6);
    double SumW = 0.0;
    double Weights[6];
    for (int32 K = 0; K < NumPieces; ++K)
    {
        Weights[K] = (K == 0) ? Rng.FRandRange(1.8, 2.9) : Rng.FRandRange(0.60, 1.50);
        SumW += Weights[K];
    }

    for (int32 K = 0; K < NumPieces; ++K)
    {
        const double PieceVol = CrumbleVol * (Weights[K] / SumW);
        // 82% комьев и камешков скатывается и оседает ПРЯМО У ПОДНОЖИЯ обрываемого края полосы (ломая прямой прямоугольный контур!).
        const bool bFallInward = (K == 0) ? (Rng.FRand() < 0.86) : (Rng.FRand() < 0.80);
        const double SideSign = bFallInward ? 1.0 : -1.0;

        const FVector Origin(
            WallWorldXY.X + InwardDir2D.X * (SideSign * Rng.FRandRange(0.5, 2.8)) + ForwardDir2D.X * Rng.FRandRange(-4.0, 2.5),
            WallWorldXY.Y + InwardDir2D.Y * (SideSign * Rng.FRandRange(0.5, 2.8)) + ForwardDir2D.Y * Rng.FRandRange(-4.0, 2.5),
            WallTopZ - Rng.FRandRange(0.4, 2.2));
        const FVector Vel(
            InwardDir2D.X * (SideSign * Rng.FRandRange(8.0, 26.0)) + ForwardDir2D.X * Rng.FRandRange(-10.0, 14.0),
            InwardDir2D.Y * (SideSign * Rng.FRandRange(8.0, 26.0)) + ForwardDir2D.Y * Rng.FRandRange(-10.0, 14.0),
            Rng.FRandRange(10.0, 32.0));

        const ESnowPieceKind Kind = (K == 0 && PieceVol > 70.0) ? ESnowPieceKind::Clump
            : (K <= 3 ? ESnowPieceKind::Pebble : ESnowPieceKind::Crumb);
        const float SizeCm = (Kind == ESnowPieceKind::Clump) ? Rng.FRandRange(2.4f, 4.1f)
            : (Kind == ESnowPieceKind::Pebble ? Rng.FRandRange(1.25f, 2.40f) : Rng.FRandRange(0.65f, 1.18f));
        const bool bFracture = (Kind == ESnowPieceKind::Clump);
        SpawnParticle(Origin, Vel, PieceVol, SizeCm, Kind, bFracture, EParticleState::Airborne);
        ++EdgeCrumbleSpawnedTotal;
    }
}

void APereulkiSnowTrial::UpdateEdgeCollapses(float DeltaSeconds, bool& bOutGridDirty)
{
    if (ActiveEdgeCollapses.IsEmpty())
    {
        return;
    }

    const double CellArea = Spacing * Spacing;
    for (int32 I = ActiveEdgeCollapses.Num() - 1; I >= 0; --I)
    {
        FEdgeCollapseEvent& Ev = ActiveEdgeCollapses[I];
        const float PrevT = FMath::Clamp(Ev.Age / FMath::Max(0.05f, Ev.Duration), 0.f, 1.f);
        Ev.Age += DeltaSeconds;
        const float CurT = FMath::Clamp(Ev.Age / FMath::Max(0.05f, Ev.Duration), 0.f, 1.f);

        // Плавная S-кривая осыпания кромки (0.24-0.44 с) — край визуально оседает и крошится комьями, а не исчезает за 1 кадр!
        const float PrevEase = static_cast<float>(Smooth01(PrevT));
        const float CurEase = static_cast<float>(Smooth01(CurT));
        const float IdealStep = (CurT >= 1.f) ? Ev.RemainingDrop : FMath::Min(Ev.RemainingDrop, Ev.TotalDrop * (CurEase - PrevEase));
        const float AvailableH = SnowHeight.IsValidIndex(Ev.CellIndex) ? SnowHeight[Ev.CellIndex] : 0.f;
        const float ActualDrop = FMath::Clamp(IdealStep, 0.f, AvailableH);

        if (ActualDrop > 0.001f)
        {
            SnowHeight[Ev.CellIndex] -= ActualDrop;
            Ev.RemainingDrop = FMath::Max(0.f, Ev.RemainingDrop - ActualDrop);
            const double DropVol = static_cast<double>(ActualDrop) * CellArea;
            ClearableRemainingVolume = FMath::Max(0.0, ClearableRemainingVolume - DropVol);
            Ev.SpawnAccumVol += static_cast<float>(DropVol);
            bOutGridDirty = true;
        }
        else if (AvailableH <= 0.001f)
        {
            Ev.RemainingDrop = 0.f;
        }

        const bool bFinished = (CurT >= 1.f) || (Ev.RemainingDrop <= 0.01f);
        if (Ev.SpawnAccumVol >= 115.f || (bFinished && Ev.SpawnAccumVol > 12.f))
        {
            const float WallTopZ = CrustHeights[Ev.CellIndex] + SnowHeight[Ev.CellIndex] + ActualDrop;
            SpawnEdgeCrumble(Ev.WallWorldXY, Ev.InwardDir2D, Ev.ForwardDir2D, WallTopZ, static_cast<double>(Ev.SpawnAccumVol));
            Ev.SpawnAccumVol = 0.f;
        }
        else if (bFinished && Ev.SpawnAccumVol > 0.f)
        {
            // Остаток менее 12 см³ возвращаем в ближайшую ячейку, чтобы не терять ни миллилитра (diff = 0).
            SnowHeight[Ev.CellIndex] += static_cast<float>(Ev.SpawnAccumVol / CellArea);
            ClearableRemainingVolume += static_cast<double>(Ev.SpawnAccumVol);
            Ev.SpawnAccumVol = 0.f;
        }

        if (bFinished)
        {
            ActiveEdgeCollapses.RemoveAtSwap(I);
        }
    }
}

double APereulkiSnowTrial::ClearRealBladeSweep(const FVector2D& FromTipXY, const FVector2D& ToTipXY,
    const FVector2D& BladeFwd2D, const FVector2D& BladeRight2D, float TipWorldZ, int32 Side)
{
    const FVector2D A = FromTipXY - SurfaceMin;
    const FVector2D B = ToTipXY - SurfaceMin;
    const FVector2D Seg = B - A;
    const double SegLen = Seg.Size();
    if (SegLen < 0.15)
    {
        return 0.0;
    }

    // Не режем снег при движении задом наперёд — только когда переднее лезвие реально врезается вперёд!
    const double SegAlong = FVector2D::DotProduct(Seg, BladeFwd2D);
    if (SegAlong < 0.12)
    {
        return 0.0;
    }
    const FVector2D AlongDir = BladeFwd2D;
    const FVector2D PerpDir = BladeRight2D;

    const double MaxReach = RealBladeHalfWidth + WallCrumbleBand + Spacing;
    const int32 X0 = FMath::Max(0, FMath::FloorToInt((FMath::Min(A.X, B.X) - MaxReach) / Spacing));
    const int32 X1 = FMath::Min(Columns - 1, FMath::CeilToInt((FMath::Max(A.X, B.X) + MaxReach) / Spacing));
    const int32 Y0 = FMath::Max(0, FMath::FloorToInt((FMath::Min(A.Y, B.Y) - MaxReach) / Spacing));
    const int32 Y1 = FMath::Min(Rows - 1, FMath::CeilToInt((FMath::Max(A.Y, B.Y) + MaxReach) / Spacing));

    const double CellArea = Spacing * Spacing;
    double BladeCutVolume = 0.0;
    double LeftCrumbleVol = 0.0;
    double RightCrumbleVol = 0.0;
    FVector2D LeftWallSum = FVector2D::ZeroVector;
    FVector2D RightWallSum = FVector2D::ZeroVector;
    float LeftWallMaxZ = 0.f;
    float RightWallMaxZ = 0.f;
    int32 LeftWallCount = 0;
    int32 RightWallCount = 0;

    // 1. Подбираем обратно на лопату осыпавшиеся камешки и комочки, но ТОЛЬКО строго в пределах ширины ковша (<= 18.58 см)!
    for (int32 I = Particles.Num() - 1; I >= 0; --I)
    {
        if (Particles[I].State != EParticleState::RestingOnStrip)
        {
            continue;
        }
        const FVector2D Rel = (FVector2D(Particles[I].Position.X, Particles[I].Position.Y) - SurfaceMin) - A;
        const double Along = FVector2D::DotProduct(Rel, AlongDir);
        const double Frac = FMath::Clamp(Along / SegAlong, 0.0, 1.0);
        const FVector2D SweepCenter = FMath::Lerp(A, B, Frac);
        const double Across = FMath::Abs(FVector2D::DotProduct((FVector2D(Particles[I].Position.X, Particles[I].Position.Y) - SurfaceMin) - SweepCenter, PerpDir));
        if (Along >= -1.0 && Along <= SegAlong + 0.5 && Across <= RealBladeHalfWidth)
        {
            BladeLoad += Particles[I].Volume;
            StripParticlesPickedUpVolume += Particles[I].Volume;
            Particles.RemoveAtSwap(I);
        }
    }

    const double BladeClearanceAboveCrust = TipWorldZ - (GroundAt(ToTipXY) + CrustOffsetZ);

    // 2. ТОЧНЫЙ ХИТБОКС ЛЕЗВИЯ: режем ТОЛЬКО там, где передняя кромка X=0 реально прошла (|Across| <= 18.58 см, Along ∈ [-0.5, SegAlong+0.15])!
    for (int32 Y = Y0; Y <= Y1; ++Y)
    {
        for (int32 X = X0; X <= X1; ++X)
        {
            const int32 I = Y * Columns + X;
            if (!ClearableMask[I] || SnowHeight[I] <= 0.001f)
            {
                continue;
            }
            const FVector2D P(X * Spacing, Y * Spacing);
            const FVector2D Rel = P - A;
            const double Along = FVector2D::DotProduct(Rel, AlongDir);
            if (Along < -0.5 || Along > SegAlong + 0.15)
            {
                continue;
            }

            // Проверка реального контакта по высоте относительно наста (поднятая лопата не режет, но на перепаде бордюра ряды не пропускаются!).
            const float SnowTopZ = CrustHeights[I] + SnowHeight[I];
            if (BladeClearanceAboveCrust > SnowHeight[I] + 1.5)
            {
                continue;
            }

            const double Frac = FMath::Clamp(Along / SegAlong, 0.0, 1.0);
            const FVector2D SweepCenter = FMath::Lerp(A, B, Frac);
            const double SignedAcross = FVector2D::DotProduct(P - SweepCenter, PerpDir);
            const double Across = FMath::Abs(SignedAcross);

            // Проверяем, подпирается ли кромка снаружи нетронутым слоем снега (на одиночной полосе — да, на тонком гребешке между соседними проходами — нет!).
            const double OutSign = (SignedAcross < 0.0) ? -1.0 : 1.0;
            const int32 OutX1 = FMath::Clamp(X + FMath::RoundToInt(OutSign * PerpDir.X), 0, Columns - 1);
            const int32 OutY1 = FMath::Clamp(Y + FMath::RoundToInt(OutSign * PerpDir.Y), 0, Rows - 1);
            const int32 OutX2 = FMath::Clamp(X + FMath::RoundToInt(OutSign * PerpDir.X * 2.0), 0, Columns - 1);
            const int32 OutY2 = FMath::Clamp(Y + FMath::RoundToInt(OutSign * PerpDir.Y * 2.0), 0, Rows - 1);
            const bool bBackedBySnowBank = (SnowHeight[OutY1 * Columns + OutX1] >= 3.0f) &&
                (SnowHeight[OutY2 * Columns + OutX2] >= 3.0f);

            // Живая рваная кромка строго внутри полосы [14.25..20.58 см] при опоре на снежный пласт; тонкий несвязанный гребешок между проходами снимается чисто!
            const double RaggedWall = 2.95 * FMath::PerlinNoise2D(P / 18.0 + FVector2D(3.1, -5.4))
                + 1.75 * FMath::PerlinNoise2D(P / 6.8 + FVector2D(-6.2, 2.7));
            const double InnerCutLimit = bBackedBySnowBank
                ? (RealBladeHalfWidth - FMath::Clamp(RaggedWall + 1.55, 0.0, 4.30))
                : RealBladeHalfWidth;

            // Лёгкий живой излом самого переднего среза на внешних углах (строго позади лезвия: 0..2.0 см -> front_overcut=0!).
            const double FrontNotch = FMath::Clamp(1.0 + 1.0 * FMath::PerlinNoise2D(P / 7.5 + FVector2D(5.3, 1.8)), 0.0, 2.1);
            if (bBackedBySnowBank && Along > SegAlong - FrontNotch && Along > SegAlong - 2.2 && Across > 15.8)
            {
                // Угловые ячейки переднего среза оставляют мягкий рваный излом, а не острый прямой угол 90°!
                continue;
            }

            if (Across <= InnerCutLimit)
            {
                // Реальный срез металлом ковша прямо до белого наста.
                const float Delta = SnowHeight[I];
                SnowHeight[I] = 0.f;
                const double CellVol = Delta * CellArea;
                BladeCutVolume += CellVol;
                const double BladeLocalY = FVector2D::DotProduct(Rel, BladeRight2D);
                if (BladeLocalY < 0.0)
                {
                    ScoopLeftCutAccum += CellVol;
                }
                else
                {
                    ScoopRightCutAccum += CellVol;
                }
            }
            else if (Across <= RealBladeHalfWidth + WallCrumbleBand && (!bBackedBySnowBank || SnowHeight[I] > 1.8f))
            {
                // ПЛАВНАЯ АНИМАЦИЯ ОСЫПАНИЯ КРАЯ (0.24-0.44 с): ставим ячейку в очередь живого обвала комьями и камешками!
                const double Ragged = 0.5 + 0.5 * FMath::PerlinNoise2D(P / 7.2 + FVector2D(4.7, -3.9));
                const double Span = FMath::Max(0.5, (RealBladeHalfWidth + WallCrumbleBand) - InnerCutLimit);
                const double CrumbleFrac = bBackedBySnowBank
                    ? ((1.0 - (Across - InnerCutLimit) / Span) * (0.48 + 0.46 * Ragged))
                    : 1.0;
                const float PlannedDrop = bBackedBySnowBank
                    ? static_cast<float>(FMath::Clamp(SnowHeight[I] * CrumbleFrac, 0.0, static_cast<double>(SnowHeight[I]) * 0.84))
                    : SnowHeight[I];
                if (PlannedDrop > 0.35f)
                {
                    // Немедленно откалываем первые 25% для мгновенного отклика кромки, а 75% осыпаются плавной анимацией!
                    const float InstantDrop = PlannedDrop * 0.25f;
                    SnowHeight[I] -= InstantDrop;
                    const double InstantVol = static_cast<double>(InstantDrop) * CellArea;
                    const FVector2D WorldP = SurfaceMin + P;
                    if (SignedAcross < 0.0)
                    {
                        LeftCrumbleVol += InstantVol;
                        LeftWallSum += WorldP;
                        LeftWallMaxZ = FMath::Max(LeftWallMaxZ, SnowTopZ);
                        ++LeftWallCount;
                    }
                    else
                    {
                        RightCrumbleVol += InstantVol;
                        RightWallSum += WorldP;
                        RightWallMaxZ = FMath::Max(RightWallMaxZ, SnowTopZ);
                        ++RightWallCount;
                    }

                    // Если ячейка ещё не осыпается — добавляем её в активную анимацию осыпания (с гарантией diff=0!).
                    FEdgeCollapseEvent* Existing = ActiveEdgeCollapses.FindByPredicate(
                        [I](const FEdgeCollapseEvent& E) { return E.CellIndex == I; });
                    if (Existing)
                    {
                        if (!bBackedBySnowBank)
                        {
                            Existing->RemainingDrop = FMath::Max(Existing->RemainingDrop, SnowHeight[I]);
                            Existing->TotalDrop = FMath::Max(Existing->TotalDrop, Existing->RemainingDrop);
                        }
                    }
                    else if (ActiveEdgeCollapses.Num() < 260)
                    {
                        FEdgeCollapseEvent Ev;
                        Ev.CellIndex = I;
                        Ev.WallWorldXY = WorldP;
                        Ev.InwardDir2D = (SignedAcross < 0.0) ? PerpDir : -PerpDir;
                        Ev.ForwardDir2D = AlongDir;
                        Ev.TotalDrop = PlannedDrop - InstantDrop;
                        Ev.RemainingDrop = Ev.TotalDrop;
                        Ev.Age = 0.f;
                        Ev.Duration = 0.28f + 0.24f * static_cast<float>(Ragged);
                        ActiveEdgeCollapses.Add(Ev);
                    }
                }
            }
        }
    }

    const double TotalCut = BladeCutVolume + LeftCrumbleVol + RightCrumbleVol;
    if (TotalCut <= 0.0)
    {
        return 0.0;
    }

    ClearableRemainingVolume = FMath::Max(0.0, ClearableRemainingVolume - TotalCut);

    // 3. Осыпание обоих живых краёв полосы: комочки и камешки падают внутрь полосы и чуть вбок (100% объёма сохраняется!).
    if (LeftWallCount > 0 && LeftCrumbleVol > 12.0)
    {
        SpawnEdgeCrumble(LeftWallSum / LeftWallCount, PerpDir, AlongDir, LeftWallMaxZ, LeftCrumbleVol);
    }
    else
    {
        BladeLoad += LeftCrumbleVol;
    }
    if (RightWallCount > 0 && RightCrumbleVol > 12.0)
    {
        SpawnEdgeCrumble(RightWallSum / RightWallCount, -PerpDir, AlongDir, RightWallMaxZ, RightCrumbleVol);
    }
    else
    {
        BladeLoad += RightCrumbleVol;
    }

    // 4. ~82% срезанного ковшом объёма набирается в ковш (комья + камешки), ~18% отлетает мелкими камешками и крошкой от кромки.
    if (BladeCutVolume > 0.0)
    {
        const double SprayFrac = 0.18;
        const double SprayVol = BladeCutVolume * SprayFrac;
        const double ScoopVol = BladeCutVolume - SprayVol;
        BladeLoad += ScoopVol;

        if (SprayVol > 70.0)
        {
            FRandomStream Rng(static_cast<int32>((ParticleRngCounter + 17u) * 2654435761u));
            const int32 NumSpray = FMath::Clamp(FMath::RoundToInt(SprayVol / 150.0), 3, 9);
            const double EachVol = SprayVol / NumSpray;
            const float GroundZ = GroundAt(ToTipXY) + CrustOffsetZ;
            const double BankEdgeX = Side < 0 ? WalkwayLeftX(ToTipXY.Y) : WalkwayRightX(ToTipXY.Y);
            for (int32 K = 0; K < NumSpray; ++K)
            {
                const FVector Start(
                    ToTipXY.X + Side * Rng.FRandRange(10.0, RealBladeHalfWidth + 1.5),
                    ToTipXY.Y + Rng.FRandRange(-6.0, 6.0),
                    GroundZ + Rng.FRandRange(3.0, 9.5));
                const double NearX = ToTipXY.X + Side * (RealBladeHalfWidth + Rng.FRandRange(10.0, 38.0));
                const double PileX = Side < 0
                    ? FMath::Min(NearX, BankEdgeX - Rng.FRandRange(12.0, 48.0))
                    : FMath::Max(NearX, BankEdgeX + Rng.FRandRange(12.0, 48.0));
                const double LandX = FMath::Clamp(FMath::Lerp(NearX, PileX, Rng.FRandRange(0.20, 0.72)),
                    SurfaceMin.X + 42.0, SurfaceMin.X + SurfaceSize.X - 42.0);
                const double LandY = FMath::Clamp(ToTipXY.Y + Rng.FRandRange(-18.0, 16.0), 776.0, 1126.0);
                const double LandZ = SnowSurfaceZAt(FVector2D(LandX, LandY)) + 1.5;
                const double FlightT = Rng.FRandRange(0.18, 0.34);
                const FVector Vel(
                    (LandX - Start.X) / FlightT,
                    (LandY - Start.Y) / FlightT,
                    (LandZ - Start.Z - 0.5 * GravityZ * FlightT * FlightT) / FlightT);
                const ESnowPieceKind Kind = (K == 0) ? ESnowPieceKind::Clump
                    : (K <= 4 ? ESnowPieceKind::Pebble : ESnowPieceKind::Crumb);
                const float Sz = (Kind == ESnowPieceKind::Clump) ? Rng.FRandRange(2.0f, 3.1f)
                    : (Kind == ESnowPieceKind::Pebble ? Rng.FRandRange(1.0f, 1.95f) : Rng.FRandRange(0.55f, 1.0f));
                SpawnParticle(Start, Vel, EachVol, Sz, Kind, Kind == ESnowPieceKind::Clump, EParticleState::Airborne);
            }
        }
        else
        {
            BladeLoad += SprayVol;
        }
    }

    return TotalCut;
}

void APereulkiSnowTrial::TriggerManualLeftThrow(const FVector& Eye, const FRotator& View)
{
    if (BladeLoad <= 1.0)
    {
        return;
    }
    TossSide = -1;
    TossTimer = 0.f;
    LeftSwipeAccum = 0.f;
    ++ManualThrowsTotal;

    const double TotalLoad = BladeLoad;
    const int32 ThrownPreset = ActivePresetIndex;
    ThrowVisualPreset = ThrownPreset >= 0 ? ThrownPreset : 8;
    ThrowVisualFill = FMath::Clamp(FMath::Max(SmoothFillRatio, GetBladeFillRatio()), 0.55f, 1.0f);
    BladeLoad = 0.0;
    ResetScoopPresetCycle();
    UpdateBladeSnowMesh(true, false);

    // Реалистичный веер из комьев, угловатых снежных камешков и крошки, вылетающих прямо с полотна ковша!
    const int32 NumPieces = FMath::Clamp(FMath::RoundToInt(TotalLoad / 420.0), 48, 105);
    FRandomStream Rng(static_cast<int32>((ParticleRngCounter + 31u + FMath::Max(0, ThrownPreset) * 19u) * 2246822519u));

    TArray<double> Weights;
    TArray<ESnowPieceKind> Kinds;
    Weights.SetNumUninitialized(NumPieces);
    Kinds.SetNumUninitialized(NumPieces);
    double SumW = 0.0;
    for (int32 K = 0; K < NumPieces; ++K)
    {
        if (K < NumPieces / 6)
        {
            Kinds[K] = ESnowPieceKind::Clump;
            Weights[K] = Rng.FRandRange(2.4, 4.2);
        }
        else if (K < (NumPieces * 3) / 5)
        {
            Kinds[K] = ESnowPieceKind::Pebble;
            Weights[K] = Rng.FRandRange(0.95, 1.95);
        }
        else
        {
            Kinds[K] = ESnowPieceKind::Crumb;
            Weights[K] = Rng.FRandRange(0.35, 0.85);
        }
        SumW += Weights[K];
    }

    const FTransform ShovelXform = ShovelMesh
        ? ShovelMesh->GetComponentTransform()
        : CurrentShovelTransform;
    const FVector BladeCenter = ShovelXform.TransformPosition(FVector(-16.0, 0.0, 2.5));

    const double TargetBaseY = FMath::Clamp(BladeCenter.Y, 792.0, 1108.0);
    const double LeftBankEdgeX = WalkwayLeftX(TargetBaseY);
    const double PileLaneX = LeftBankEdgeX - 70.0;

    for (int32 K = 0; K < NumPieces; ++K)
    {
        const double PartVol = TotalLoad * (Weights[K] / SumW);
        const double LX = Rng.FRandRange(-31.5, -1.5);
        const double LY = Rng.FRandRange(-15.8, 15.8);
        const double LZ = ScoopSurfaceZ(LX, LY) + Rng.FRandRange(0.8, 4.2);
        const FVector Start = ShovelXform.TransformPosition(FVector(LX, LY, LZ));

        const bool bStrayEdge = (K % 20 == 0);
        const double LandX = bStrayEdge
            ? (LeftBankEdgeX + Rng.FRandRange(2.0, 14.0))
            : FMath::Clamp(PileLaneX + Rng.FRandRange(-48.0, 44.0), SurfaceMin.X + 44.0, LeftBankEdgeX - 18.0);
        const double LandY = FMath::Clamp(TargetBaseY + Rng.FRandRange(-46.0, 42.0), 780.0, 1122.0);
        const double LandZ = SnowSurfaceZAt(FVector2D(LandX, LandY)) + 2.0;

        const double HorizDist = FVector2D::Distance(FVector2D(Start.X, Start.Y), FVector2D(LandX, LandY));
        const double BaseFlightT = bStrayEdge
            ? FMath::Clamp(HorizDist / 305.0, 0.34, 0.52)
            : FMath::Clamp(HorizDist / 290.0, 0.48, 0.80);
        const double FlightT = BaseFlightT * Rng.FRandRange(0.84, 1.20);
        const FVector Vel(
            (LandX - Start.X) / FlightT,
            (LandY - Start.Y) / FlightT,
            (LandZ - Start.Z - 0.5 * GravityZ * FlightT * FlightT) / FlightT);

        const float VisualSz = (Kinds[K] == ESnowPieceKind::Clump) ? Rng.FRandRange(2.8f, 4.8f)
            : (Kinds[K] == ESnowPieceKind::Pebble ? Rng.FRandRange(1.15f, 2.35f) : Rng.FRandRange(0.55f, 1.05f));
        SpawnParticle(Start, Vel, PartVol, VisualSz, Kinds[K], Kinds[K] == ESnowPieceKind::Clump, EParticleState::Airborne);
    }

    BurstAge = 0.f;
    BurstOrigin = BladeCenter;
}

void APereulkiSnowTrial::UpdateParticles(float DeltaSeconds, bool& bOutGridDirty)
{
    if (Particles.IsEmpty())
    {
        return;
    }

    const float SubDt = FMath::Clamp(DeltaSeconds, 0.004f, 0.045f);
    int32 StripRestCount = 0;
    int32 PileRestCount = 0;
    for (const FSnowParticle& Pl : Particles)
    {
        if (Pl.State == EParticleState::RestingInPile)
        {
            ++PileRestCount;
        }
    }

    TArray<FSnowParticle> PendingSplits;

    for (int32 I = Particles.Num() - 1; I >= 0; --I)
    {
        FSnowParticle& P = Particles[I];

        if (P.State == EParticleState::Airborne)
        {
            P.Velocity.Z += GravityZ * SubDt;
            P.Velocity *= (1.0 - 0.40 * SubDt);
            P.Position += P.Velocity * SubDt;
            P.Rotation += P.AngularVel * SubDt;

            P.Position.X = FMath::Clamp(P.Position.X, SurfaceMin.X + 30.0, SurfaceMin.X + SurfaceSize.X - 30.0);
            P.Position.Y = FMath::Clamp(P.Position.Y, SurfaceMin.Y + 22.0, SurfaceMin.Y + SurfaceSize.Y - 26.0);
            if (IsOnSteps(P.Position.X, P.Position.Y))
            {
                P.Position.Y = 762.0;
                P.Velocity.Y = FMath::Abs(P.Velocity.Y) * 0.30;
            }

            FVector2D Slope(0.0, 0.0);
            const float SurfZ = SnowSurfaceZAt(FVector2D(P.Position.X, P.Position.Y), &Slope);
            const float FloorContactZ = SurfZ + P.Scale.Z * 0.36f;

            if (P.Position.Z <= FloorContactZ)
            {
                P.Position.Z = FloorContactZ;

                // Крупный падающий комок при ударе о снег реально раскалывается на 2-3 мелких камешка с точным сохранением объёма!
                if (P.bCanFracture && P.Velocity.Z < -120.0 && P.Volume > 180.0 && Particles.Num() + PendingSplits.Num() < MaxActiveParticles - 6)
                {
                    P.bCanFracture = false;
                    FRandomStream Rng(static_cast<int32>((P.Seed + 41u) * 2654435761u));
                    const int32 NumKids = Rng.RandRange(2, 3);
                    const double ChildTotalVol = P.Volume * 0.45;
                    P.Volume -= ChildTotalVol;
                    P.Scale *= 0.78;
                    for (int32 C = 0; C < NumKids; ++C)
                    {
                        const double Ang = Rng.FRandRange(0.0, 2.0 * UE_PI);
                        FSnowParticle Kid;
                        Kid.Seed = ++ParticleRngCounter;
                        Kid.Volume = ChildTotalVol / NumKids;
                        Kid.Position = P.Position + FVector(FMath::Cos(Ang) * 2.5, FMath::Sin(Ang) * 2.5, 1.2);
                        Kid.Velocity = FVector(
                            P.Velocity.X * 0.30 + FMath::Cos(Ang) * Rng.FRandRange(18.0, 46.0),
                            P.Velocity.Y * 0.30 + FMath::Sin(Ang) * Rng.FRandRange(18.0, 46.0),
                            Rng.FRandRange(22.0, 58.0));
                        Kid.Rotation = FRotator(Rng.FRandRange(0.f, 360.f), Rng.FRandRange(0.f, 360.f), Rng.FRandRange(0.f, 360.f));
                        Kid.AngularVel = FRotator(Rng.FRandRange(-450.f, 450.f), Rng.FRandRange(-450.f, 450.f), Rng.FRandRange(-450.f, 450.f));
                        const double KSz = Rng.FRandRange(0.85, 1.65);
                        Kid.Scale = FVector(KSz * Rng.FRandRange(0.8, 1.3), KSz * Rng.FRandRange(0.8, 1.3), KSz * Rng.FRandRange(0.5, 0.85));
                        Kid.Radius = static_cast<float>(KSz * 1.2);
                        Kid.Kind = (C == 0) ? ESnowPieceKind::Pebble : ESnowPieceKind::Crumb;
                        Kid.State = EParticleState::Airborne;
                        Kid.bCanFracture = false;
                        PendingSplits.Add(Kid);
                    }
                }

                if (P.Velocity.Z < -48.0)
                {
                    P.Velocity.Z = -P.Velocity.Z * 0.10;
                    P.Velocity.X = P.Velocity.X * 0.30 - Slope.X * 38.0;
                    P.Velocity.Y = P.Velocity.Y * 0.30 - Slope.Y * 38.0;
                    P.AngularVel *= 0.38f;
                }
                else
                {
                    P.Velocity.Z = 0.0;
                    P.Velocity.X = (P.Velocity.X - Slope.X * 110.0 * SubDt) * FMath::Max(0.0, 1.0 - 8.5 * SubDt);
                    P.Velocity.Y = (P.Velocity.Y - Slope.Y * 110.0 * SubDt) * FMath::Max(0.0, 1.0 - 8.5 * SubDt);
                    P.AngularVel *= FMath::Max(0.f, 1.f - 10.f * SubDt);
                    if (FVector2D(P.Velocity.X, P.Velocity.Y).SizeSquared() < 150.0)
                    {
                        P.Velocity = FVector::ZeroVector;
                        P.AngularVel = FRotator::ZeroRotator;
                        P.RestAge = 0.f;

                        const int32 GX = FMath::Clamp(FMath::RoundToInt((P.Position.X - SurfaceMin.X) / Spacing), 0, Columns - 1);
                        const int32 GY = FMath::Clamp(FMath::RoundToInt((P.Position.Y - SurfaceMin.Y) / Spacing), 0, Rows - 1);
                        const bool bOnClearedStrip = IsInsideClearable(P.Position.X, P.Position.Y) &&
                            SnowHeight[GY * Columns + GX] < 2.2f;
                        if (bOnClearedStrip)
                        {
                            P.State = EParticleState::RestingOnStrip;
                            P.Position.Z = SurfZ + P.Scale.Z * 0.32f;
                        }
                        else
                        {
                            P.State = EParticleState::RestingInPile;
                            const int32 PileIdx = P.Position.X < StripCenter.X ? 0 : 1;
                            SideDepositedVolume[PileIdx] += P.Volume;
                            ++PileRestCount;

                            const double FuseVol = P.Volume * 0.65;
                            if (FuseVol > 10.0)
                            {
                                const double TargetX = IsInsideClearable(P.Position.X, P.Position.Y)
                                    ? (PileIdx == 0 ? WalkwayLeftX(P.Position.Y) - 38.0 : WalkwayRightX(P.Position.Y) + 38.0)
                                    : P.Position.X;
                                const double TargetY = FMath::Clamp(P.Position.Y, 782.0, 1122.0);
                                DepositLumpyMound(FVector2D(TargetX, TargetY), FuseVol, 38.0, P.Seed, false);
                                P.Volume -= FuseVol;
                                bOutGridDirty = true;
                            }
                            const float NewSurfZ = SnowSurfaceZAt(FVector2D(P.Position.X, P.Position.Y));
                            P.Position.Z = NewSurfZ + P.Scale.Z * 0.32f;
                        }
                    }
                }
            }
        }
        else if (P.State == EParticleState::RestingInPile)
        {
            P.RestAge += SubDt;
            const float SurfZ = SnowSurfaceZAt(FVector2D(P.Position.X, P.Position.Y));
            P.Position.Z = SurfZ + P.Scale.Z * 0.32f;

            if (PileRestCount > MaxPileParticles || (P.RestAge >= ParticleCompactionAge && PileRestCount > MinKeepPileParticles))
            {
                CompactParticleToHeightfield(P);
                Particles.RemoveAtSwap(I);
                --PileRestCount;
                bOutGridDirty = true;
            }
        }
        else
        {
            P.RestAge += SubDt;
            ++StripRestCount;
        }
    }

    for (const FSnowParticle& Kid : PendingSplits)
    {
        Particles.Add(Kid);
        ++ParticlesSpawnedTotal;
    }

    while (StripRestCount > MaxStripParticles)
    {
        int32 OldestStrip = INDEX_NONE;
        float BestAge = -1.f;
        for (int32 I = 0; I < Particles.Num(); ++I)
        {
            if (Particles[I].State == EParticleState::RestingOnStrip && Particles[I].RestAge > BestAge)
            {
                BestAge = Particles[I].RestAge;
                OldestStrip = I;
            }
        }
        if (OldestStrip == INDEX_NONE)
        {
            break;
        }
        FSnowParticle Merged = Particles[OldestStrip];
        Particles.RemoveAtSwap(OldestStrip);
        --StripRestCount;
        const double Y = FMath::Clamp(Merged.Position.Y, 785.0, 1118.0);
        const double EdgeX = Merged.Position.X < StripCenter.X ? WalkwayLeftX(Y) - 34.0 : WalkwayRightX(Y) + 34.0;
        DepositLumpyMound(FVector2D(EdgeX, Y), Merged.Volume, 32.0, Merged.Seed, false);
        SideDepositedVolume[EdgeX < StripCenter.X ? 0 : 1] += Merged.Volume;
        bOutGridDirty = true;
    }
}

void APereulkiSnowTrial::CompactParticleToHeightfield(const FSnowParticle& P)
{
    double TargetX = P.Position.X;
    const double TargetY = FMath::Clamp(P.Position.Y, 782.0, 1122.0);
    if (IsInsideClearable(TargetX, TargetY))
    {
        TargetX = TargetX < StripCenter.X ? WalkwayLeftX(TargetY) - 38.0 : WalkwayRightX(TargetY) + 38.0;
    }
    DepositLumpyMound(FVector2D(TargetX, TargetY), P.Volume, 38.0, P.Seed, false);
    ++ParticlesCompactedTotal;
}

void APereulkiSnowTrial::DepositLumpyMound(const FVector2D& CenterWorld, double Volume,
    double Radius, uint32 Seed, bool bAllowClearableEdge)
{
    if (Volume <= 0.0)
    {
        return;
    }
    const FVector2D LocalCenter = CenterWorld - SurfaceMin;
    const int32 X0 = FMath::Max(2, FMath::FloorToInt((LocalCenter.X - Radius - Spacing) / Spacing));
    const int32 X1 = FMath::Min(Columns - 3, FMath::CeilToInt((LocalCenter.X + Radius + Spacing) / Spacing));
    const int32 Y0 = FMath::Max(2, FMath::FloorToInt((LocalCenter.Y - Radius - Spacing) / Spacing));
    const int32 Y1 = FMath::Min(Rows - 3, FMath::CeilToInt((LocalCenter.Y + Radius + Spacing) / Spacing));

    TArray<double> Weights;
    TArray<int32> Cells;
    double WeightSum = 0.0;
    const FVector2D SeedShift(static_cast<double>((Seed * 37u) % 97u), static_cast<double>((Seed * 73u) % 89u));

    for (int32 Y = Y0; Y <= Y1; ++Y)
    {
        const double Wy = SurfaceMin.Y + Y * Spacing;
        for (int32 X = X0; X <= X1; ++X)
        {
            const double Wx = SurfaceMin.X + X * Spacing;
            if (IsOnSteps(Wx, Wy))
            {
                continue;
            }
            const int32 I = Y * Columns + X;
            if (!bAllowClearableEdge && ClearableMask[I])
            {
                continue;
            }
            const double D = FVector2D::Distance(FVector2D(X * Spacing, Y * Spacing), LocalCenter);
            if (D >= Radius)
            {
                continue;
            }
            const double BaseW = Smooth01(1.0 - D / Radius);
            const double Lumpy = 0.65
                + 0.45 * FMath::PerlinNoise2D(FVector2D(Wx, Wy) / 22.0 + SeedShift)
                + 0.25 * FMath::PerlinNoise2D(FVector2D(Wx, Wy) / 11.0 - SeedShift * 0.5);
            double BorderTaper = 1.0;
            if (!bAllowClearableEdge)
            {
                const double BorderDist = Wx < StripCenter.X
                    ? FMath::Max(0.0, WalkwayLeftX(Wy) - Wx)
                    : FMath::Max(0.0, Wx - WalkwayRightX(Wy));
                BorderTaper = FMath::Lerp(0.08, 1.0, Smooth01(BorderDist / 28.0));
            }
            const double W = BaseW * FMath::Max(0.22, Lumpy) * BorderTaper * FMath::Max(0.25, static_cast<double>(MarginBlend[I]));
            if (W > 1e-5)
            {
                Cells.Add(I);
                Weights.Add(W);
                WeightSum += W;
            }
        }
    }

    if (WeightSum <= 1e-6)
    {
        return;
    }

    const double CellArea = Spacing * Spacing;
    const double Scale = Volume / (WeightSum * CellArea);
    for (int32 K = 0; K < Cells.Num(); ++K)
    {
        SnowHeight[Cells[K]] += static_cast<float>(Weights[K] * Scale);
    }

    RelaxRepose(FMath::Max(2, X0 - 9), FMath::Min(Columns - 3, X1 + 9),
        FMath::Max(2, Y0 - 9), FMath::Min(Rows - 3, Y1 + 9), 9);
}

void APereulkiSnowTrial::RelaxRepose(int32 MinX, int32 MaxX, int32 MinY, int32 MaxY, int32 Iterations)
{
    static const int32 DX[4] = { 1, -1, 0, 0 };
    static const int32 DY[4] = { 0, 0, 1, -1 };

    for (int32 Iter = 0; Iter < Iterations; ++Iter)
    {
        for (int32 Y = MinY; Y <= MaxY; ++Y)
        {
            for (int32 X = MinX; X <= MaxX; ++X)
            {
                const int32 I = Y * Columns + X;
                if (ClearableMask[I] || SnowHeight[I] <= InitialSnow[I] + 0.5f)
                {
                    continue;
                }
                for (int32 Dir = 0; Dir < 4; ++Dir)
                {
                    const int32 NX = X + DX[Dir];
                    const int32 NY = Y + DY[Dir];
                    const int32 NI = NY * Columns + NX;
                    if (ClearableMask[NI] || IsOnSteps(SurfaceMin.X + NX * Spacing, SurfaceMin.Y + NY * Spacing))
                    {
                        continue;
                    }
                    const float Diff = SnowHeight[I] - SnowHeight[NI];
                    if (Diff > MaxReposeDelta)
                    {
                        const float Transfer = (Diff - MaxReposeDelta) * 0.22f;
                        SnowHeight[I] -= Transfer;
                        SnowHeight[NI] += Transfer;
                    }
                }
            }
        }
    }
}

void APereulkiSnowTrial::RecordRealFootstep(const FVector2D& PawnXY, const FVector2D& MoveDir)
{
    const FVector2D Right(-MoveDir.Y, MoveDir.X);
    const FVector2D BootPos = PawnXY + Right * (FootstepParity ? 11.0 : -11.0);
    FootstepParity = 1 - FootstepParity;

    if (!IsInsideClearable(BootPos.X, BootPos.Y))
    {
        return;
    }
    const int32 CX = FMath::Clamp(FMath::RoundToInt((BootPos.X - SurfaceMin.X) / Spacing), 0, Columns - 1);
    const int32 CY = FMath::Clamp(FMath::RoundToInt((BootPos.Y - SurfaceMin.Y) / Spacing), 0, Rows - 1);
    if (SnowHeight[CY * Columns + CX] > 1.5f)
    {
        return;
    }

    bool bChanged = false;
    for (int32 Y = FMath::Max(CrustY0, CY - 4); Y <= FMath::Min(CrustY1, CY + 4); ++Y)
    {
        for (int32 X = FMath::Max(CrustX0, CX - 4); X <= FMath::Min(CrustX1, CX + 4); ++X)
        {
            const FVector2D P(SurfaceMin.X + X * Spacing, SurfaceMin.Y + Y * Spacing);
            const FVector2D Rel = P - BootPos;
            const double Along = FVector2D::DotProduct(Rel, MoveDir);
            const double Across = FVector2D::DotProduct(Rel, Right);
            const double Ellip = FMath::Square(Along / 14.0) + FMath::Square(Across / 7.5);
            if (Ellip < 1.0)
            {
                const int32 I = Y * Columns + X;
                const float Indent = static_cast<float>(0.85 * Smooth01(1.0 - Ellip));
                if (Indent > CrustFootprintIndent[I])
                {
                    CrustFootprintIndent[I] = Indent;
                    bChanged = true;
                }
            }
        }
    }
    if (bChanged)
    {
        UpdateCrustGeometry();
    }
}

void APereulkiSnowTrial::UpdateCrustGeometry()
{
    const int32 CW = CrustX1 - CrustX0 + 1;
    const int32 CH = CrustY1 - CrustY0 + 1;

    for (int32 Y = CrustY0; Y <= CrustY1; ++Y)
    {
        const double Wy = SurfaceMin.Y + Y * Spacing;
        for (int32 X = CrustX0; X <= CrustX1; ++X)
        {
            const double Wx = SurfaceMin.X + X * Spacing;
            const int32 GI = Y * Columns + X;
            const int32 CI = (Y - CrustY0) * CW + (X - CrustX0);

            const double LeftX = WalkwayLeftX(Wy);
            const double RightX = WalkwayRightX(Wy);
            const double OutX = FMath::Max(0.0, FMath::Max(LeftX - Wx, Wx - RightX));
            const double OutY = FMath::Max(0.0, FMath::Max(ClearMin.Y - Wy, Wy - ClearMax.Y));
            const double Tuck = Smooth01(FMath::Sqrt(OutX * OutX + OutY * OutY) / 8.0);

            // Плотный БЕЛЫЙ наст двора под полосой (чистый 2K Snow 004: БЕЗ серого затемнения, без плитки и асфальта!).
            const float Micro = static_cast<float>(
                0.85 * FMath::PerlinNoise2D(FVector2D(Wx, Wy) / 28.0 + FVector2D(2.1, 5.4))
                + 0.38 * FMath::PerlinNoise2D(FVector2D(Wx, Wy) / 11.0 + FVector2D(-4.6, 2.3))
                + 0.22 * FMath::Sin(Wx * 0.52 + 0.60 * FMath::PerlinNoise2D(FVector2D(Wx, Wy) / 34.0)));
            const float Indent = CrustFootprintIndent[GI];
            const float Z = CrustHeights[GI] + Micro - Indent - static_cast<float>(7.5 * Tuck) - (IsOnSteps(Wx, Wy) ? 6.0f : 0.f);
            CrustVerts[CI] = FVector(X * Spacing, Y * Spacing, Z);
            CrustUVs[CI] = FVector2D(static_cast<float>(Wx / 147.0), static_cast<float>(Wy / 147.0));

            // Светлый плотный белый снег (0.91..0.99) с читаемой текстурой Snow 004 (DetailWeight = 0.85).
            const float NoiseTone = static_cast<float>(0.94 + 0.05 * FMath::PerlinNoise2D(FVector2D(Wx, Wy) / 30.0 + FVector2D(-3.3, 1.9)));
            const float CrustShade = FMath::Clamp(NoiseTone - Indent * 0.11f, 0.82f, 1.0f);
            CrustColors[CI] = FLinearColor(CrustShade, 0.85f, 0.f, 1.f);
        }
    }

    for (int32 Y = 0; Y < CH; ++Y)
    {
        const int32 Up = FMath::Max(0, Y - 1) * CW;
        const int32 Dn = FMath::Min(CH - 1, Y + 1) * CW;
        for (int32 X = 0; X < CW; ++X)
        {
            const int32 R = Y * CW;
            const FVector DX = CrustVerts[R + FMath::Min(X + 1, CW - 1)] - CrustVerts[R + FMath::Max(0, X - 1)];
            const FVector DY = CrustVerts[Dn + X] - CrustVerts[Up + X];
            CrustNormals[R + X] = FVector::CrossProduct(DX, DY).GetSafeNormal();
        }
    }

    if (!bCrustCreated)
    {
        CrustLayer->CreateMeshSection_LinearColor(0, CrustVerts, CrustIndices, CrustNormals, CrustUVs, CrustColors, {}, false, false);
        bCrustCreated = true;
    }
    else
    {
        CrustLayer->UpdateMeshSection_LinearColor(0, CrustVerts, CrustNormals, CrustUVs, CrustColors, {});
    }
}

void APereulkiSnowTrial::UpdateSnowGeometry()
{
    for (int32 Y = 0; Y < Rows; ++Y)
    {
        const double Ly = Y * Spacing;
        const double Wy = SurfaceMin.Y + Ly;
        for (int32 X = 0; X < Columns; ++X)
        {
            const double Lx = X * Spacing;
            const double Wx = SurfaceMin.X + Lx;
            const int32 I = Y * Columns + X;

            const float H = SnowHeight[I];
            float WorldZ = CrustHeights[I] + H;

            // Опускаем ниже наста ТОЛЬКО реально расчищенные ячейки внутри дорожки (НИКОГДА не проваливаем внешний нетронутый периметр!).
            if (ClearableMask[I] && H < 1.65f)
            {
                const float Blend = static_cast<float>(Smooth01((H - 0.15f) / 1.50f));
                WorldZ = FMath::Lerp(CrustHeights[I] - ClearedSinkZ, CrustHeights[I] + 1.65f, Blend);
            }
            if (IsOnSteps(Wx, Wy))
            {
                WorldZ = CrustHeights[I] - 6.0f;
            }
            else if (MarginBlend[I] < 0.999f)
            {
                const float Excess = FMath::Max(0.f, H - InitialSnow[I]);
                const float UntouchedMask = 1.f - static_cast<float>(Smooth01(Excess / 3.5));
                // Мягкая подгибка только на самом краю, чтобы снег двора сходился бесшовно без серых провалов слева!
                WorldZ -= (1.f - MarginBlend[I]) * 2.1f * UntouchedMask;
            }

            // Лёгкий органический сдвиг вершин в плоскости XY внутри дорожки — рвёт геометрию сетки, чтобы срез НЕ выглядел «по линейке»!
            const double Zone = ClearableZoneMask(Wx, Wy);
            const double JitterMask = Smooth01((MarginBlend[I] - 0.18) / 0.45) * (0.25 + 0.75 * Zone);
            const double JitX = 0.78 * JitterMask * FMath::PerlinNoise2D(FVector2D(Wx, Wy) / 8.5 + FVector2D(5.1, -2.7));
            const double JitY = 0.78 * JitterMask * FMath::PerlinNoise2D(FVector2D(Wx, Wy) / 8.5 + FVector2D(-3.4, 7.6));
            Vertices[I] = FVector(Lx + JitX, Ly + JitY, WorldZ);

            // Чёткая светотень разноразмерных снежных бугров + мягкая тень среза ТОЛЬКО в зоне расчистки (край двора остаётся чистым белым!).
            const float HL = SnowHeight[Y * Columns + FMath::Max(0, X - 1)];
            const float HR = SnowHeight[Y * Columns + FMath::Min(Columns - 1, X + 1)];
            const float HU = SnowHeight[FMath::Max(0, Y - 1) * Columns + X];
            const float HD = SnowHeight[FMath::Min(Rows - 1, Y + 1) * Columns + X];
            const float AvgNeighborH = 0.25f * (HL + HR + HU + HD);
            const float MoundCurv = FMath::Clamp((H - AvgNeighborH) * 0.15f, -0.09f, 0.06f);
            const float CutShadeBase = ClearableMask[I]
                ? FMath::Lerp(0.84f, 0.99f, static_cast<float>(Smooth01(H / 6.0)))
                : 0.98f;
            const float LipShade = FMath::Clamp(CutShadeBase + MoundCurv, 0.80f, 1.0f);
            const float Excess = FMath::Max(0.f, H - InitialSnow[I]);
            const float DetailWeight = FMath::Clamp(
                FMath::Max(static_cast<float>(Smooth01((Zone - 0.55) / 0.45)),
                    static_cast<float>(Smooth01(Excess / 3.0f))),
                0.f, 1.f);
            VertexColors[I] = FLinearColor(LipShade, DetailWeight, 0.f, 1.f);
        }
    }

    for (int32 Y = 0; Y < Rows; ++Y)
    {
        const int32 Up = FMath::Max(0, Y - 1) * Columns;
        const int32 Dn = FMath::Min(Rows - 1, Y + 1) * Columns;
        for (int32 X = 0; X < Columns; ++X)
        {
            const int32 R = Y * Columns;
            const FVector DX = Vertices[R + FMath::Min(X + 1, Columns - 1)] - Vertices[R + FMath::Max(0, X - 1)];
            const FVector DY = Vertices[Dn + X] - Vertices[Up + X];
            FVector N = FVector::CrossProduct(DX, DY).GetSafeNormal();
            if (N.Z < 0.28f)
            {
                N = FVector(N.X * 0.90f, N.Y * 0.90f, FMath::Max(N.Z, 0.32f)).GetSafeNormal();
            }
            Normals[R + X] = N;
        }
    }

    if (!bLayerCreated)
    {
        SnowLayer->CreateMeshSection_LinearColor(0, Vertices, SnowIndices, Normals, SnowUVs, VertexColors, {}, false, false);
        bLayerCreated = true;
    }
    else
    {
        SnowLayer->UpdateMeshSection_LinearColor(0, Vertices, Normals, SnowUVs, VertexColors, {});
    }
}

void APereulkiSnowTrial::RebuildParticleMesh()
{
    if (!ParticleLayer)
    {
        return;
    }
    if (Particles.IsEmpty())
    {
        ParticleLayer->ClearAllMeshSections();
        return;
    }

    ParticleVerts.Reset(Particles.Num() * 40);
    ParticleNormals.Reset(Particles.Num() * 40);
    ParticleUVs.Reset(Particles.Num() * 40);
    ParticleColors.Reset(Particles.Num() * 40);
    ParticleIndices.Reset(Particles.Num() * 40);

    for (const FSnowParticle& P : Particles)
    {
        const int32 KindInt = (P.Kind == ESnowPieceKind::Clump) ? 0 : (P.Kind == ESnowPieceKind::Pebble ? 1 : 2);
        const float AO = (P.State == EParticleState::Airborne) ? 1.0f : 0.95f;
        AppendSnowPiece(KindInt, P.Position, P.Rotation.Quaternion(), P.Scale, P.Seed, AO,
            ParticleVerts, ParticleNormals, ParticleUVs, ParticleColors, ParticleIndices);
    }

    ParticleLayer->CreateMeshSection_LinearColor(0, ParticleVerts, ParticleIndices, ParticleNormals, ParticleUVs, ParticleColors, {}, false, false);
    ParticleLayer->SetMaterial(0, ChunkSnowMID);
}

void APereulkiSnowTrial::UpdateBladeSnowMesh(bool bForceRebuild, bool bForceClear)
{
    if (!BladeSnowMesh)
    {
        return;
    }

    const bool bThrowPeel = !bForceClear && (TossTimer < 0.16f) &&
        ThrowVisualPreset >= 0 && ThrowVisualPreset < ShovelPresets.Num() && ThrowVisualFill > 0.05f;
    const float PeelFrac = bThrowPeel ? FMath::Clamp(TossTimer / 0.16f, 0.f, 1.f) : 0.f;

    const int32 RenderPreset = bThrowPeel ? ThrowVisualPreset : ActivePresetIndex;
    const float RawFill = bForceClear ? 0.f : (bThrowPeel ? ThrowVisualFill * (1.f - PeelFrac * 0.72f) : FMath::Max(SmoothFillRatio, GetBladeFillRatio() * 0.85f));
    const float Fill = FMath::Clamp(RawFill, 0.f, 1.f);
    const bool bShouldShow = !bForceClear && RenderPreset >= 0 && RenderPreset < ShovelPresets.Num() &&
        (bThrowPeel || (Fill > 0.02f && TossTimer >= TossDuration));

    if (!bShouldShow)
    {
        if (LastBuiltPresetIndex != -1)
        {
            BladeSnowMesh->ClearAllMeshSections();
            BladeSnowMesh->SetVisibility(false);
            LastBuiltPresetIndex = -1;
            LastBuiltAnimProgress = -1.f;
            LastBuiltFillScale = -1.f;
        }
        return;
    }

    const float AnimT = bThrowPeel ? 1.f : FMath::Clamp(ScoopAnimProgress, 0.f, 1.f);
    if (!bForceRebuild && !bThrowPeel && LastBuiltPresetIndex == RenderPreset &&
        FMath::Abs(AnimT - LastBuiltAnimProgress) < 0.020f &&
        FMath::Abs(Fill - LastBuiltFillScale) < 0.020f)
    {
        BladeSnowMesh->SetVisibility(true);
        return;
    }

    const FShovelPreset& P = ShovelPresets[RenderPreset];
    // Непрерывный прогрессивный накат снега от передней кромки ковша к задней стенке по мере толчка вперёд!
    const float TierMinFill = (P.Tier == 0) ? 0.04f : (P.Tier == 1 ? 0.25f : (P.Tier == 2 ? 0.54f : 0.82f));
    const float TierMaxFill = (P.Tier == 0) ? 0.28f : (P.Tier == 1 ? 0.58f : (P.Tier == 2 ? 0.86f : 1.00f));
    const float LocalFillT = FMath::Clamp((Fill - TierMinFill) / FMath::Max(0.12f, TierMaxFill - TierMinFill), 0.f, 1.f);
    const float ContinuousProgress = FMath::Clamp(FMath::Max(AnimT, 0.35f + 0.65f * LocalFillT), 0.f, 1.f);
    const float PeelShiftY = bThrowPeel ? (-15.0f * static_cast<float>(Smooth01(PeelFrac))) : 0.f;
    const float PeelLiftZ = bThrowPeel ? (4.5f * FMath::Sin(PeelFrac * UE_PI)) : 0.f;
    const float PeelScale = bThrowPeel ? (1.f - 0.55f * PeelFrac) : 1.f;
    TArray<FVector> BVerts;
    TArray<FVector> BNorms;
    TArray<FVector2D> BUVs;
    TArray<FLinearColor> BCols;
    TArray<int32> BTris;
    BVerts.Reserve(6400);
    BNorms.Reserve(6400);
    BUVs.Reserve(6400);
    BCols.Reserve(6400);
    BTris.Reserve(6400);

    // 1. Базовый рельефный слой слежавшегося снега (постепенно накатывается от лезвия к задней стенке ковша).
    if (P.bHasBaseBed)
    {
        const int32 NX = 15;
        const int32 NY = 15;
        const float BedGrow = static_cast<float>(Smooth01(ContinuousProgress / 0.72)) * FMath::Lerp(0.68f, 1.08f, static_cast<float>(Smooth01(Fill))) * PeelScale;
        const float BedSlideX = (1.0f - static_cast<float>(Smooth01(ContinuousProgress))) * 5.8f;
        const double ActiveRearX = FMath::Lerp(FMath::Max(static_cast<double>(P.BedXMin), -11.5), static_cast<double>(P.BedXMin), Smooth01(FMath::Max(ContinuousProgress, Fill)));
        const int32 BaseVertOffset = BVerts.Num();

        TArray<FVector> BedPts;
        TArray<float> BedHeights;
        BedPts.SetNumUninitialized(NX * NY);
        BedHeights.SetNumUninitialized(NX * NY);
        for (int32 IX = 0; IX < NX; ++IX)
        {
            const double RawX = FMath::Lerp(ActiveRearX, static_cast<double>(P.BedXMax), IX / static_cast<double>(NX - 1));
            const double LX = FMath::Clamp(RawX + BedSlideX, -33.6, 1.2);
            for (int32 IY = 0; IY < NY; ++IY)
            {
                const double LY = FMath::Lerp(static_cast<double>(P.BedYMin), static_cast<double>(P.BedYMax), IY / static_cast<double>(NY - 1));
                const float PanZ = ScoopSurfaceZ(LX, LY);
                float H = EvaluateBedHeightLocal(static_cast<float>(ActiveRearX), P.BedXMax, P.BedYMin, P.BedYMax,
                    P.BedPeakHeight, P.BedCenterBiasY, P.BedRoughness, P.BedSeed, RawX, LY) * BedGrow;
                if (P.Id == 8 && AnimT < 0.85f)
                {
                    H += 1.4f * FMath::Sin(AnimT * UE_PI) * static_cast<float>(Smooth01(H / 2.5));
                }
                else if (P.Id == 7)
                {
                    const float RearW = static_cast<float>(Smooth01((-18.0 - RawX) / 14.0));
                    H += 1.6f * RearW * FMath::Sin(AnimT * UE_PI);
                }
                BedHeights[IX * NY + IY] = H;
                const float Z = IsInsideShaftCollar(LX, LY) ? (PanZ - 0.6f) : (PanZ + H + (H > 0.08f ? 0.14f : -0.45f) + PeelLiftZ);
                BedPts[IX * NY + IY] = FVector(LX, LY + PeelShiftY, Z);
            }
        }

        for (int32 IX = 0; IX < NX; ++IX)
        {
            for (int32 IY = 0; IY < NY; ++IY)
            {
                const int32 I = IX * NY + IY;
                const FVector& Pos = BedPts[I];
                const FVector DX = BedPts[FMath::Min(IX + 1, NX - 1) * NY + IY] - BedPts[FMath::Max(IX - 1, 0) * NY + IY];
                const FVector DY = BedPts[IX * NY + FMath::Min(IY + 1, NY - 1)] - BedPts[IX * NY + FMath::Max(IY - 1, 0)];
                FVector N = FVector::CrossProduct(DX, DY).GetSafeNormal();
                if (N.Z < 0.0) N = -N;
                const FVector SoftSnowN = FVector(N.X * 0.78, N.Y * 0.78, FMath::Lerp(0.48, 1.0, (N.Z + 1.0) * 0.5)).GetSafeNormal();
                BVerts.Add(Pos);
                BNorms.Add(SoftSnowN);
                BUVs.Add(FVector2D(static_cast<float>(Pos.X * 0.075), static_cast<float>(Pos.Y * 0.075)));
                const float HeightShade = FMath::Clamp(0.84f + BedHeights[I] * 0.025f, 0.80f, 1.0f);
                BCols.Add(FLinearColor(HeightShade, 1.0f, 0.f, 1.f));
            }
        }
        for (int32 IX = 0; IX + 1 < NX; ++IX)
        {
            for (int32 IY = 0; IY + 1 < NY; ++IY)
            {
                const int32 A = BaseVertOffset + IX * NY + IY;
                const int32 B = A + 1;
                const int32 C = A + NY;
                const int32 D = C + 1;
                const float MaxCellH = FMath::Max(
                    FMath::Max(BedHeights[IX * NY + IY], BedHeights[IX * NY + IY + 1]),
                    FMath::Max(BedHeights[(IX + 1) * NY + IY], BedHeights[(IX + 1) * NY + IY + 1]));
                if (MaxCellH < 0.06f)
                {
                    continue;
                }
                const double MidX = 0.25 * (BVerts[A].X + BVerts[B].X + BVerts[C].X + BVerts[D].X);
                const double MidY = 0.25 * (BVerts[A].Y + BVerts[B].Y + BVerts[C].Y + BVerts[D].Y);
                if (IsInsideShaftCollar(MidX, MidY))
                {
                    continue;
                }
                BTris.Append({ A, B, C, B, D, C });
            }
        }
    }

    // 2. Уникальная анимация набора для КАЖДОГО из 10 пресетов — плавный заезд по мере толчка вперёд без скачков!
    const float PieceAnimT = ContinuousProgress;
    for (int32 SIdx = 0; SIdx < P.Pieces.Num(); ++SIdx)
    {
        const FShovelPieceSlot& S = P.Pieces[SIdx];
        if (PieceAnimT < S.AppearT)
        {
            continue;
        }

        FVector CurPos = S.RestPos;
        FRotator CurRot = S.RestRot;
        FVector CurScale = S.Scale;

        if (S.FractureParentIdx >= 0 && P.Pieces.IsValidIndex(S.FractureParentIdx))
        {
            // Осколок/камешек, вылетающий из расколовшегося комка!
            const FShovelPieceSlot& Parent = P.Pieces[S.FractureParentIdx];
            const float LocalT = FMath::Clamp((PieceAnimT - S.AppearT) / FMath::Max(0.12f, 1.0f - S.AppearT), 0.f, 1.f);
            const float Ease = static_cast<float>(Smooth01(LocalT));
            const FVector Origin = Parent.RestPos + FVector(0.0, 0.0, 0.6);
            CurPos = FMath::Lerp(Origin, S.RestPos, Ease);
            CurPos.Z += S.FractureOffset.Z * FMath::Sin(LocalT * UE_PI);
            const float FloorZ = ScoopSurfaceZ(CurPos.X, CurPos.Y) + CurScale.Z * 0.36f;
            CurPos.Z = FMath::Max(CurPos.Z, FloorZ);
            CurRot = S.RestRot + S.RollAmount * (1.f - Ease);
            CurScale = S.Scale * FMath::Lerp(0.45f, 1.0f, FMath::Min(1.f, LocalT * 2.5f));
        }
        else
        {
            const float LocalT = FMath::Clamp((PieceAnimT - S.AppearT) / FMath::Max(0.18f, 0.92f - S.AppearT), 0.f, 1.f);
            const float Ease = static_cast<float>(Smooth01(LocalT));
            const float Arc = FMath::Sin(LocalT * UE_PI);

            double CurX = FMath::Lerp(static_cast<double>(S.SlideStartX), S.RestPos.X, Ease);
            double CurY = FMath::Lerp(static_cast<double>(S.SlideStartY), S.RestPos.Y, Ease);
            double ExtraZ = S.HopHeight * Arc;

            // Особая индивидуальная кинематика каждого пресета (0..9):
            if (P.Id == 1)
            {
                // SlabCrackSplit: плитки едут вместе, затем резко расходятся в стороны на t > 0.45!
                const float Split = static_cast<float>(Smooth01((LocalT - 0.42f) / 0.45f));
                CurY = FMath::Lerp(S.RestPos.Y * 0.45, S.RestPos.Y, Split);
            }
            else if (P.Id == 2)
            {
                // GranularRipple: тройная волна перекатывающихся камешков.
                ExtraZ += 0.9 * FMath::Abs(FMath::Sin(LocalT * UE_PI * 2.0f)) * (1.f - Ease);
            }
            else if (P.Id == 3)
            {
                // CenterPlowHeave: центральные комья вспучиваются вверх, боковые камешки скатываются в стороны.
                const bool bCenter = FMath::Abs(S.RestPos.Y) < 6.0;
                ExtraZ += bCenter ? (2.2 * Arc) : (0.6 * Arc);
                if (!bCenter)
                {
                    CurY = FMath::Lerp(FMath::Sign(S.RestPos.Y) * 3.5, S.RestPos.Y, Ease);
                }
            }
            else if (P.Id == 4 || P.Id == 5)
            {
                // Диагональный срез с левого или правого угла ковша.
                const double CornerY = (P.Id == 4) ? -15.5 : 15.5;
                CurY = FMath::Lerp(CornerY, S.RestPos.Y, Ease);
            }
            else if (P.Id == 6)
            {
                // LayeredBuckle: средние комья выпучиваются при подпоре спереди.
                ExtraZ += 1.6 * Arc * FMath::Clamp(static_cast<float>((S.RestPos.X + 26.0) / 16.0), 0.f, 1.f);
            }
            else if (P.Id == 7)
            {
                // RearWallClimb: быстрый заброс до задней стенки X=-32, затем верхние камешки чуть скатываются вперёд (+X).
                const float Overshoot = FMath::Sin(LocalT * UE_PI) * 3.8f;
                CurX = FMath::Clamp(CurX - Overshoot, -32.6, -1.0);
                ExtraZ += 2.2 * Arc;
            }
            else if (P.Id == 8)
            {
                // CompressionCrest: подъём и оседание плотного гребня.
                ExtraZ += 1.9 * Arc * (1.0 - FMath::Clamp(FMath::Abs(S.RestPos.Y) / 16.0, 0.0, 1.0));
            }
            else if (P.Id == 9)
            {
                // OverflowWave: широкая волна камешков и крошки переваливает к самым бортам ковша.
                CurY = FMath::Lerp(S.RestPos.Y * 0.62, S.RestPos.Y, Ease);
                ExtraZ += 1.5 * Arc;
            }

            CurX = FMath::Clamp(CurX, -32.8, 1.8);
            CurY = FMath::Clamp(CurY, -16.8, 16.8);
            const float SlidePanZ = ScoopSurfaceZ(CurX, CurY);
            const float SlideBedZ = P.bHasBaseBed
                ? EvaluateBedHeightLocal(P.BedXMin, P.BedXMax, P.BedYMin, P.BedYMax,
                    P.BedPeakHeight, P.BedCenterBiasY, P.BedRoughness, P.BedSeed, CurX, CurY) * static_cast<float>(Smooth01(AnimT / 0.70))
                : 0.f;
            const float TargetZ = FMath::Lerp(SlidePanZ + S.Scale.Z * 0.40f, S.RestPos.Z, Ease);
            const float JostleZ = (CurrentPushEffort > 0.05f && AnimT > 0.85f)
                ? (0.28f * CurrentPushEffort * FMath::Sin(ScoopJostlePhase + static_cast<float>(S.Seed % 17u) * 0.6f))
                : 0.f;
            CurPos = FVector(CurX, CurY, FMath::Max(SlidePanZ + SlideBedZ + S.Scale.Z * 0.34f, TargetZ) + ExtraZ + FMath::Max(0.f, JostleZ));
            CurRot = S.RestRot + S.RollAmount * (1.f - Ease);

            // Если комок раскалывается во время анимации — после BreakAtT он слегка уменьшается, уступая объём осколкам.
            if (S.BreakAtT >= 0.f && AnimT >= S.BreakAtT)
            {
                const float Shrink = static_cast<float>(Smooth01((AnimT - S.BreakAtT) / 0.18f));
                CurScale = S.Scale * FMath::Lerp(1.0f, 0.74f, Shrink);
            }
        }

        const int32 KindInt = (S.Kind == ESnowPieceKind::Clump) ? 0 : (S.Kind == ESnowPieceKind::Pebble ? 1 : 2);
        const float PieceAO = (KindInt == 0) ? 0.98f : (KindInt == 1 ? 0.94f : 0.90f);
        const FVector FinalPos = CurPos + FVector(0.0, PeelShiftY, PeelLiftZ);
        const FVector FinalScale = CurScale * PeelScale;
        AppendSnowPiece(KindInt, FinalPos, CurRot.Quaternion(), FinalScale, S.Seed, PieceAO,
            BVerts, BNorms, BUVs, BCols, BTris);
    }

    if (BVerts.IsEmpty())
    {
        BladeSnowMesh->ClearAllMeshSections();
        BladeSnowMesh->SetVisibility(false);
        LastBuiltPresetIndex = -1;
        return;
    }

    BladeSnowMesh->CreateMeshSection_LinearColor(0, BVerts, BTris, BNorms, BUVs, BCols, {}, false, false);
    BladeSnowMesh->SetMaterial(0, ChunkSnowMID);
    BladeSnowMesh->SetVisibility(true);
    LastBuiltPresetIndex = RenderPreset;
    LastBuiltAnimProgress = AnimT;
    LastBuiltFillScale = Fill;
}

void APereulkiSnowTrial::HideTool()
{
    bWasCutting = false;
    bHasLastBladeTip = false;
    bHasLastYaw = false;
    bHasLastPawn = false;
    bHasSmoothedShovel = false;
    ManualLift = 0.f;
    SmoothFillRatio = 0.f;
    ThrowVisualPreset = -1;
    ThrowVisualFill = 0.f;
    LeftSwipeAccum = 0.f;
    CurrentSpeedScale = 1.f;
    CurrentPushEffort = 0.f;
    BladeEngageAlpha = 0.f;
    PushBiteRecoil = 0.f;
    BurstAge = BurstDuration;
    TossTimer = TossDuration;
    if (ShovelMesh)
    {
        ShovelMesh->SetVisibility(false);
        BladeSnowMesh->SetVisibility(false);
        Burst->SetVisibility(false);
    }
}

void APereulkiSnowTrial::Advance(float DeltaSeconds, const FVector& PawnLocation,
    const FVector& Eye, const FRotator& View, float ForwardInput, float MouseDeltaX, float MouseDeltaY,
    bool bPushHeld, bool bManualThrowClick)
{
    const float SafeDt = FMath::Clamp(DeltaSeconds, 0.004f, 0.08f);
    MipPinTimer += SafeDt;
    if (MipPinTimer >= 15.0f)
    {
        MipPinTimer = 0.f;
        KeepSnowTexturesSharp();
    }

    bool bGridDirty = false;
    if (!ActiveEdgeCollapses.IsEmpty())
    {
        UpdateEdgeCollapses(SafeDt, bGridDirty);
    }
    if (!Particles.IsEmpty())
    {
        UpdateParticles(SafeDt, bGridDirty);
    }

    if (!IsNear(PawnLocation))
    {
        if (bGridDirty)
        {
            UpdateSnowGeometry();
        }
        if (!Particles.IsEmpty())
        {
            RebuildParticleMesh();
        }
        HideTool();
        return;
    }

    const FVector Forward3D = View.Vector();
    const FVector2D Forward2D = FVector2D(Forward3D.X, Forward3D.Y).GetSafeNormal();
    const FVector2D CurPawnXY(PawnLocation.X, PawnLocation.Y);
    double ForwardStepCm = 0.0;

    if (bHasLastPawn)
    {
        const FVector2D DeltaP = CurPawnXY - LastPawnXY;
        const double StepLen = DeltaP.Size();
        if (StepLen > 0.05 && StepLen < 120.0)
        {
            ForwardStepCm = FVector2D::DotProduct(DeltaP, Forward2D);
            FootstepAccum += static_cast<float>(StepLen);
            if (FootstepAccum >= 62.f)
            {
                FootstepAccum = 0.f;
                RecordRealFootstep(CurPawnXY, DeltaP / StepLen);
            }
        }
    }
    LastPawnXY = CurPawnXY;
    bHasLastPawn = true;

    BurstAge = FMath::Min(BurstAge + SafeDt, BurstDuration + 0.1f);
    TossTimer = FMath::Min(TossTimer + SafeDt, TossDuration + 0.1f);

    if (!ShovelMesh)
    {
        MakePlayerShovel();
        MakeBurst();
    }

    const bool bInTossAnim = TossTimer < TossDuration;
    const float YawDelta = bHasLastYaw ? FRotator::NormalizeAxis(View.Yaw - LastYaw) : 0.f;
    LastYaw = View.Yaw;
    bHasLastYaw = true;

    // 1. Ручной подъём полной/нагруженной лопаты мышью вверх.
    if (!bInTossAnim)
    {
        if (BladeLoad >= MinManualThrowLoad)
        {
            const float PitchLift = static_cast<float>(Smooth01((View.Pitch - (-26.0)) / 16.0));
            const float MouseBoost = FMath::Max(0.f, MouseDeltaY) * 0.045f;
            const float TargetLift = FMath::Clamp(FMath::Max(PitchLift, ManualLift * 0.96f + MouseBoost), 0.f, 1.f);
            const float FinalLift = (View.Pitch < -27.0f && MouseDeltaY <= 0.f) ? PitchLift : TargetLift;
            ManualLift = FMath::FInterpTo(ManualLift, FinalLift, SafeDt, 11.5f);
        }
        else
        {
            ManualLift = FMath::FInterpTo(ManualLift, 0.f, SafeDt, 10.f);
        }
    }

    // 2. Ручной бросок ВЛЕВО — только после подъёма мышью и маха влево (без автоброска!).
    if (!bInTossAnim && IsLiftedWithSnow())
    {
        const float TurnLeft = FMath::Max(0.f, -YawDelta);
        if (TurnLeft > 0.05f)
        {
            LeftSwipeAccum += TurnLeft;
        }
        else if (YawDelta > 2.5f)
        {
            LeftSwipeAccum = 0.f;
        }
        else
        {
            LeftSwipeAccum = FMath::Max(0.f, LeftSwipeAccum - 38.f * SafeDt);
        }

        const float LeftRate = TurnLeft / SafeDt;
        const bool bManualLeftGesture = (LeftRate >= 46.f && LeftSwipeAccum >= 4.0f) ||
            (LeftSwipeAccum >= 15.0f) ||
            (bManualThrowClick && ManualLift >= 0.35f);
        if (bManualLeftGesture)
        {
            CurrentShovelTransform = ComputeShovelTransform(Eye, View, false, false);
            ShovelMesh->SetWorldTransform(CurrentShovelTransform);
            ShovelMesh->SetVisibility(true);
            TriggerManualLeftThrow(Eye, View);
        }
    }
    else if (!bInTossAnim)
    {
        LeftSwipeAccum = FMath::Max(0.f, LeftSwipeAccum - 60.f * SafeDt);
    }

    // 3. ЕДИНАЯ ГЕОМЕТРИЯ ЛОПАТЫ И ХИТБОКСА с плавным опусканием лезвия в снег и силовой отдачей при упоре!
    const bool bMovingForward = (ForwardInput > 0.10f) || (ForwardStepCm > 0.35);
    const bool bBladeLowered = (ManualLift < 0.25f) && (TossTimer >= TossDuration);
    const bool bTryLower = bBladeLowered && (bMovingForward || bPushHeld);

    const float TargetEngage = bTryLower ? 1.0f : 0.0f;
    BladeEngageAlpha = FMath::FInterpTo(BladeEngageAlpha, TargetEngage, SafeDt, bTryLower ? 16.0f : 9.5f);

    // Предварительный трансформ лезвия для проверки реального касания снега кромкой X=0.
    FTransform CandidateXform = ComputeShovelTransform(Eye, View, bWasCutting, bTryLower);
    float EdgeSnowTopZ = -10000.f;
    const float SnowAtEdgeCm = MeasureSnowAtRealBladeLip(CandidateXform, EdgeSnowTopZ);
    const bool bEdgeTouchingSnow = bTryLower && (BladeEngageAlpha > 0.35f) && (SnowAtEdgeCm > 0.35f) &&
        (CandidateXform.GetLocation().Z <= EdgeSnowTopZ + 1.5f);
    const bool bPushingIntoSnow = bEdgeTouchingSnow && bMovingForward;
    const bool bFullNow = IsBladeFull();

    const float TargetBite = bPushingIntoSnow
        ? FMath::Clamp(0.45f + 0.55f * GetBladeFillRatio(), 0.f, 1.f)
        : 0.f;
    PushBiteRecoil = FMath::FInterpTo(PushBiteRecoil, TargetBite, SafeDt, TargetBite > PushBiteRecoil ? 12.f : 10.f);
    if (bPushingIntoSnow)
    {
        ScoopJostlePhase += SafeDt * 14.0f + static_cast<float>(FMath::Max(0.0, ForwardStepCm)) * 0.22f;
    }

    // Финальный плавный трансформ визуальной лопаты без рывков (совпадает с хитбоксом на 100%!).
    const FTransform TargetShovelXform = ComputeShovelTransform(Eye, View, bPushingIntoSnow, bTryLower);
    const double DistJump = FVector::DistSquared(SmoothedTipPos, TargetShovelXform.GetLocation());
    if (!bHasSmoothedShovel || DistJump > 6400.0)
    {
        SmoothedTipPos = TargetShovelXform.GetLocation();
        SmoothedShovelQuat = TargetShovelXform.GetRotation();
        bHasSmoothedShovel = true;
    }
    else
    {
        const float PosRate = bInTossAnim ? 24.0f : (bPushingIntoSnow ? 17.5f : 21.0f);
        const float RotRate = bInTossAnim ? 22.0f : 16.0f;
        SmoothedTipPos = FMath::VInterpTo(SmoothedTipPos, TargetShovelXform.GetLocation(), SafeDt, PosRate);
        SmoothedShovelQuat = FMath::QInterpTo(SmoothedShovelQuat, TargetShovelXform.GetRotation(), SafeDt, RotRate);
    }
    CurrentShovelTransform = FTransform(SmoothedShovelQuat, SmoothedTipPos, FVector::OneVector);
    ShovelMesh->SetWorldTransform(CurrentShovelTransform);
    ShovelMesh->SetVisibility(true);

    const FVector CurTip3D = CurrentShovelTransform.GetLocation();
    const FVector2D CurTipXY(CurTip3D.X, CurTip3D.Y);
    const FVector2D BladeFwd2D = FVector2D(CurrentShovelTransform.GetUnitAxis(EAxis::X).X, CurrentShovelTransform.GetUnitAxis(EAxis::X).Y).GetSafeNormal();
    const FVector2D BladeRight2D = FVector2D(CurrentShovelTransform.GetUnitAxis(EAxis::Y).X, CurrentShovelTransform.GetUnitAxis(EAxis::Y).Y).GetSafeNormal();

    double SweptVol = 0.0;
    if (bTryLower && bMovingForward && !bFullNow)
    {
        if (!bHasLastBladeTip || (!bWasCutting && FVector2D::DistSquared(LastBladeTipXY, CurTipXY) > 256.0))
        {
            LastBladeTipXY = CurTipXY;
        }
        if (FVector2D::DistSquared(LastBladeTipXY, CurTipXY) > 0.09)
        {
            SweptVol = ClearRealBladeSweep(LastBladeTipXY, CurTipXY, BladeFwd2D, BladeRight2D, static_cast<float>(CurTip3D.Z), -1);
            LastBladeTipXY = CurTipXY;
            if (SweptVol > 0.0)
            {
                bGridDirty = true;
            }
        }
    }
    else
    {
        LastBladeTipXY = CurTipXY;
    }
    bHasLastBladeTip = true;
    bWasCutting = bTryLower && bMovingForward;

    // 4. Плавное прогрессивное заполнение ковша (без резких скачков) и анимация заезда снега.
    const float TargetFill = GetBladeFillRatio();
    SmoothFillRatio = (TargetFill <= 0.001f)
        ? 0.f
        : FMath::FInterpTo(SmoothFillRatio, TargetFill, SafeDt, 6.5f);
    const float ForwardSpeed = static_cast<float>(FMath::Max(0.0, ForwardStepCm) / SafeDt);
    UpdatePresetSelection(TargetFill, ForwardSpeed, SweptVol);
    if (ActivePresetIndex >= 0 && ScoopAnimProgress < 1.f)
    {
        const float MotionBoost = static_cast<float>(FMath::Max(0.0, ForwardStepCm)) * 0.018f;
        ScoopAnimProgress = FMath::Min(1.f, ScoopAnimProgress + SafeDt * 2.05f + MotionBoost);
    }

    // 5. Сопротивление снега (замедление) и силовая тряска камеры — только при реальном контакте лезвия со снегом!
    const bool bCuttingOrBlocked = bPushingIntoSnow || (bTryLower && bMovingForward && SweptVol > 10.0);
    float TargetSpeed = 1.0f;
    float TargetEffort = 0.0f;
    if (bCuttingOrBlocked)
    {
        const float EffectiveSnow = FMath::Max(SnowAtEdgeCm, SweptVol > 10.0 ? 7.5f : 0.f);
        const float DepthW = static_cast<float>(Smooth01((EffectiveSnow - 0.5) / 7.5));
        if (IsBladeFull())
        {
            const float FullBlockW = static_cast<float>(Smooth01((EffectiveSnow - 0.5) / 3.5));
            TargetSpeed = FMath::Lerp(1.0f, 0.18f, FullBlockW);
            TargetEffort = 0.34f * FullBlockW;
        }
        else
        {
            const float Fill = GetBladeFillRatio();
            const float PushScale = FMath::Lerp(0.46f, 0.27f, Fill);
            TargetSpeed = FMath::Lerp(1.0f, PushScale, DepthW);
            TargetEffort = FMath::Lerp(0.66f, 1.0f, Fill) * DepthW;
        }
    }

    CurrentSpeedScale = FMath::FInterpTo(CurrentSpeedScale, TargetSpeed, SafeDt,
        TargetSpeed < CurrentSpeedScale ? 11.f : 14.f);
    CurrentPushEffort = FMath::FInterpTo(CurrentPushEffort, TargetEffort, SafeDt,
        TargetEffort > CurrentPushEffort ? 12.f : 16.f);
    if (CurrentPushEffort > 0.01f)
    {
        EffortPhase += SafeDt * (15.0f + 5.0f * GetBladeFillRatio()) + static_cast<float>(FMath::Max(0.0, ForwardStepCm)) * 0.24f;
    }

    if (bGridDirty)
    {
        UpdateSnowGeometry();
    }
    RebuildParticleMesh();
    UpdateBladeSnowMesh(false, false);
    DrawBurst(View);
}

void APereulkiSnowTrial::MakePlayerShovel()
{
    ShovelMesh = NewObject<UStaticMeshComponent>(this, TEXT("PlayerSnowShovelMesh"));
    AddInstanceComponent(ShovelMesh);
    ShovelMesh->SetupAttachment(GetRootComponent());
    ConfigureVisual(*ShovelMesh);
    ShovelMesh->SetStaticMesh(PlayerShovelMeshAsset);
    ShovelMesh->SetRelativeScale3D(FVector::OneVector);
    ShovelMesh->SetBoundsScale(4.0f);
    ShovelMesh->SetVisibility(false);
    ShovelMesh->RegisterComponent();

    BladeSnowMesh = NewObject<UProceduralMeshComponent>(this, TEXT("PlayerShovelSnowPieces"));
    AddInstanceComponent(BladeSnowMesh);
    BladeSnowMesh->SetupAttachment(ShovelMesh);
    ConfigureVisual(*BladeSnowMesh);
    BladeSnowMesh->SetRelativeTransform(FTransform::Identity);
    BladeSnowMesh->SetBoundsScale(4.0f);
    BladeSnowMesh->SetMaterial(0, ChunkSnowMID);
    BladeSnowMesh->SetVisibility(false);
    BladeSnowMesh->RegisterComponent();
    LastBuiltPresetIndex = -1;
}

void APereulkiSnowTrial::MakeBurst()
{
    Burst = NewObject<UProceduralMeshComponent>(this, TEXT("SnowTrialFlakes"));
    AddInstanceComponent(Burst);
    Burst->SetupAttachment(GetRootComponent());
    ConfigureVisual(*Burst);
    Burst->SetBoundsScale(4.0f);
    Burst->SetVisibility(false);
    Burst->RegisterComponent();

    FlakePositions.SetNumZeroed(FlakeCount * 4);
    FRandomStream Random(571);
    TArray<int32> Indices;
    for (int32 Index = 0; Index < FlakeCount; ++Index)
    {
        const int32 Base = Index * 4;
        Indices.Append({ Base, Base + 2, Base + 1, Base, Base + 3, Base + 2 });
        FlakeVelocities.Add(FVector(
            Random.FRandRange(95.0, 220.0),
            Random.FRandRange(-55.0, 55.0),
            Random.FRandRange(45.0, 130.0)));
    }
    Burst->CreateMeshSection_LinearColor(0, FlakePositions, Indices, {}, {}, {}, {}, false, false);
    Burst->SetMaterial(0, ToolMaterial(*this, FLinearColor(0.95, 0.97, 0.99)));
}

void APereulkiSnowTrial::DrawBurst(const FRotator& View)
{
    const float Age = BurstAge;
    const bool bActive = Age < BurstDuration;
    Burst->SetVisibility(bActive);
    if (!bActive)
    {
        return;
    }
    Burst->SetWorldLocation(BurstOrigin);
    const FRotationMatrix Camera(View);
    const FVector Right = Camera.GetUnitAxis(EAxis::Y);
    const FVector Up = Camera.GetUnitAxis(EAxis::Z);
    const float Dir = TossSide >= 0 ? 1.f : -1.f;
    for (int32 Index = 0; Index < FlakeCount; ++Index)
    {
        const FVector& Velocity = FlakeVelocities[Index];
        const FVector At = FVector(Dir * Velocity.X, Velocity.Y, Velocity.Z) * (Age + 0.015f)
            - FVector(0, 0, 260.0 * Age * Age);
        const float Size = (1.f - Age / BurstDuration) * (0.45f + 0.18f * (Index % 4));
        const int32 Base = Index * 4;
        FlakePositions[Base] = At + Size * (-Right - Up);
        FlakePositions[Base + 1] = At + Size * (-Right + Up);
        FlakePositions[Base + 2] = At + Size * (Right + Up);
        FlakePositions[Base + 3] = At + Size * (Right - Up);
    }
    Burst->UpdateMeshSection_LinearColor(0, FlakePositions, {}, {}, {}, {});
}

double APereulkiSnowTrial::ComputeTotalGridVolume() const
{
    double Sum = 0.0;
    const double CellArea = Spacing * Spacing;
    for (float H : SnowHeight)
    {
        Sum += H * CellArea;
    }
    return Sum;
}

double APereulkiSnowTrial::ComputeTotalParticleVolume() const
{
    double Sum = 0.0;
    for (const FSnowParticle& P : Particles)
    {
        Sum += P.Volume;
    }
    for (const FEdgeCollapseEvent& Ev : ActiveEdgeCollapses)
    {
        Sum += static_cast<double>(Ev.SpawnAccumVol);
    }
    return Sum;
}

float APereulkiSnowTrial::MaxSideRise(int32 Side) const
{
    const int32 XStart = Side < 0 ? 12 : FMath::FloorToInt((ClearMax.X - SurfaceMin.X) / Spacing);
    const int32 XEnd = Side < 0 ? FMath::CeilToInt((ClearMin.X - SurfaceMin.X) / Spacing) : Columns - 12;
    float MaxRise = 0.f;
    for (int32 Y = 10; Y < Rows - 10; ++Y)
    {
        for (int32 X = XStart; X <= XEnd; ++X)
        {
            const int32 I = Y * Columns + X;
            MaxRise = FMath::Max(MaxRise, SnowHeight[I] - InitialSnow[I]);
        }
    }
    for (const FSnowParticle& P : Particles)
    {
        if (P.State == EParticleState::RestingInPile && ((Side < 0 && P.Position.X < StripCenter.X) || (Side > 0 && P.Position.X >= StripCenter.X)))
        {
            const int32 GX = FMath::Clamp(FMath::RoundToInt((P.Position.X - SurfaceMin.X) / Spacing), 0, Columns - 1);
            const int32 GY = FMath::Clamp(FMath::RoundToInt((P.Position.Y - SurfaceMin.Y) / Spacing), 0, Rows - 1);
            const int32 I = GY * Columns + GX;
            const float TopRise = static_cast<float>(P.Position.Z + P.Scale.Z - (CrustHeights[I] + InitialSnow[I]));
            MaxRise = FMath::Max(MaxRise, TopRise);
        }
    }
    return MaxRise;
}

#if !UE_BUILD_SHIPPING
bool APereulkiSnowTrial::VerifyShovelBefore(const FVector& PawnLocation, const FRotator& View)
{
    if (!SnowLayer || !CrustLayer || !ParticleLayer || !PlayerShovelMeshAsset ||
        !WalkwaySnowMID || !ChunkSnowMID || ShovelPresets.Num() != NumShovelPresets)
    {
        UE_LOG(LogTemp, Error, TEXT("PEREULKI_SNOW_TRIAL_QA неверные ассеты, материалы или число пресетов."));
        return false;
    }

    Advance(0.04f, PawnLocation, PawnLocation + FVector(0, 0, 72.0), View, 0.f, 0.f, 0.f, false, false);
    const FVector Forward2D = FVector(View.Vector().X, View.Vector().Y, 0.0).GetSafeNormal();
    const FVector Right2D = FRotationMatrix(FRotator(0, View.Yaw, 0)).GetUnitAxis(EAxis::Y);
    const FVector ToBlade = ShovelMesh ? (ShovelMesh->GetComponentLocation() - PawnLocation) : FVector::ZeroVector;
    const double AheadDist = FVector::DotProduct(FVector(ToBlade.X, ToBlade.Y, 0.0), Forward2D);
    const double SideOffset = FMath::Abs(FVector::DotProduct(FVector(ToBlade.X, ToBlade.Y, 0.0), Right2D));

    // Проверяем, что при стоянии на месте снег не срезается!
    const bool bNoIdleCut = FMath::IsNearlyEqual(ClearableRemainingVolume, InitialClearableVolume, 1.0);
    // Проверяем уникальность всех 10 пресетов.
    TSet<int32> Signatures;
    for (const FShovelPreset& P : ShovelPresets)
    {
        int32 Clumps = 0, Pebbles = 0, Crumbs = 0;
        for (const FShovelPieceSlot& S : P.Pieces)
        {
            if (S.Kind == ESnowPieceKind::Clump) ++Clumps;
            else if (S.Kind == ESnowPieceKind::Pebble) ++Pebbles;
            else ++Crumbs;
        }
        Signatures.Add(P.Tier * 100000 + Clumps * 1000 + Pebbles * 10 + (P.bHasBaseBed ? 1 : 0) + FMath::RoundToInt(P.BedCenterBiasY * 10.f));
    }

    const bool bOk = ShovelMesh && ShovelMesh->IsVisible() && ShovelMesh->GetStaticMesh() == PlayerShovelMeshAsset &&
        AheadDist > 115.0 && AheadDist < 140.0 && SideOffset < 4.0 && bNoIdleCut && Signatures.Num() == NumShovelPresets &&
        CurrentSpeedScale > 0.99f && CurrentPushEffort < 0.01f;
    UE_LOG(LogTemp, Display, TEXT("PEREULKI_SNOW_TRIAL_QA %s shovel_before mesh=%s presets=%d unique=%d idle_cut=%d ahead=%.1fcm side=%.1fcm"),
        bOk ? TEXT("PASS") : TEXT("FAIL"), *PlayerShovelMeshAsset->GetName(), ShovelPresets.Num(), Signatures.Num(),
        bNoIdleCut ? 0 : 1, AheadDist, SideOffset);
    return bOk;
}

bool APereulkiSnowTrial::VerifyHitboxPrecision(FVector& OutCameraPos, FRotator& OutCameraRot)
{
    // Плавно опускаем лопату и толкаем вперёд по X=1260 от края дорожки (~68 см прохода) — проверяем точный хитбокс, плавный упор и набор!
    const double X = 1260.0;
    const FRotator PushView(-35.f, -90.f, 0.f);
    // 4 кадра плавного опускания лопаты перед входом в снег.
    for (int32 Warm = 0; Warm < 4; ++Warm)
    {
        const FVector StartP(X, 1272.0, GroundAt(FVector2D(X, 1185.0)) + 90.0);
        Advance(0.045f, StartP, StartP + FVector(0, 0, 72.0), PushView, 0.f, 0.f, 0.f, true, false);
    }
    double LastY = 1267.0;
    for (int32 Step = 0; Step <= 15; ++Step)
    {
        LastY = 1267.0 - Step * 4.6;
        const FVector PawnPos(X, LastY, GroundAt(FVector2D(X, FMath::Min(LastY, 1185.0))) + 90.0);
        Advance(0.045f, PawnPos, PawnPos + FVector(0, 0, 72.0), PushView, 1.0f, 0.f, 0.f, true, false);
    }

    const FVector RealTip = ShovelMesh ? ShovelMesh->GetComponentLocation() : FVector(X, LastY - 132.0, 0.0);
    const float PushSpeedScale = CurrentSpeedScale;
    const float PushEffortNow = CurrentPushEffort;
    const float EngageNow = BladeEngageAlpha;

    // 1. Ни одна ячейка спереди дальше 3.5 см от реальной кромки лезвия X=0 не должна быть тронута!
    int32 FrontOvercut = 0;
    for (double TestY = ClearMin.Y + 10.0; TestY <= RealTip.Y - 3.6; TestY += Spacing)
    {
        for (double TestX = RealTip.X - 24.0; TestX <= RealTip.X + 24.0; TestX += Spacing)
        {
            const int32 GX = FMath::Clamp(FMath::RoundToInt((TestX - SurfaceMin.X) / Spacing), 0, Columns - 1);
            const int32 GY = FMath::Clamp(FMath::RoundToInt((TestY - SurfaceMin.Y) / Spacing), 0, Rows - 1);
            const int32 I = GY * Columns + GX;
            if (ClearableMask[I] && InitialSnow[I] - SnowHeight[I] > 0.05f)
            {
                ++FrontOvercut;
            }
        }
    }

    // 2. Ни одна ячейка сбоку дальше 3.5 см от боковых стенок ковша (|dX| >= 18.58 + 3.5 = 22.08 см) не должна быть тронута!
    int32 SideOvercut = 0;
    for (double TestY = RealTip.Y; TestY <= ClearMax.Y - 4.0; TestY += Spacing)
    {
        for (const double SideSign : { -1.0, 1.0 })
        {
            for (double Offset = RealBladeHalfWidth + 3.6; Offset <= RealBladeHalfWidth + 24.0; Offset += Spacing)
            {
                const double TestX = RealTip.X + SideSign * Offset;
                const int32 GX = FMath::Clamp(FMath::RoundToInt((TestX - SurfaceMin.X) / Spacing), 0, Columns - 1);
                const int32 GY = FMath::Clamp(FMath::RoundToInt((TestY - SurfaceMin.Y) / Spacing), 0, Rows - 1);
                const int32 I = GY * Columns + GX;
                if (ClearableMask[I] && InitialSnow[I] - SnowHeight[I] > 0.05f)
                {
                    ++SideOvercut;
                }
            }
        }
    }

    // 3. Внутри реальной полосы лезвия (|dX| <= 13.5 см) снег чисто срезан до белого наста!
    int32 UncutInside = 0;
    for (double TestY = RealTip.Y + 4.5; TestY <= ClearMax.Y - 12.0; TestY += Spacing)
    {
        for (double TestX = RealTip.X - 13.5; TestX <= RealTip.X + 13.5; TestX += Spacing)
        {
            const int32 GX = FMath::Clamp(FMath::RoundToInt((TestX - SurfaceMin.X) / Spacing), 0, Columns - 1);
            const int32 GY = FMath::Clamp(FMath::RoundToInt((TestY - SurfaceMin.Y) / Spacing), 0, Rows - 1);
            const int32 I = GY * Columns + GX;
            if (ClearableMask[I] && SnowHeight[I] > 0.5f)
            {
                ++UncutInside;
            }
        }
    }

    // 4. Проверяем, что на уже расчищенной полосе замедление и тряска пропадают.
    const FVector CleanPawn(X, LastY + 75.0, GroundAt(FVector2D(X, FMath::Min(LastY + 75.0, 1185.0))) + 90.0);
    for (int32 K = 0; K < 16; ++K)
    {
        Advance(0.045f, CleanPawn, CleanPawn + FVector(0, 0, 72.0), PushView, 1.0f, 0.f, 0.f, true, false);
    }
    const float CleanSpeedScale = CurrentSpeedScale;
    const float CleanEffort = CurrentPushEffort;

    // Возвращаем лопату точно в момент набора (t=0.52) в точке среза для кадра набора и комьев в ковше!
    const FVector ShotPawn(X, LastY, GroundAt(FVector2D(X, FMath::Min(LastY, 1185.0))) + 90.0);
    LastPawnXY = FVector2D(X, LastY);
    bWasCutting = true;
    BladeEngageAlpha = 1.0f;
    PushBiteRecoil = 0.72f;
    CurrentPushEffort = 0.78f;
    ScoopAnimProgress = 0.52f;
    CurrentShovelTransform = ComputeShovelTransform(ShotPawn + FVector(0, 0, 72.0), PushView, true, true);
    SmoothedTipPos = CurrentShovelTransform.GetLocation();
    SmoothedShovelQuat = CurrentShovelTransform.GetRotation();
    bHasSmoothedShovel = true;
    ShovelMesh->SetWorldTransform(CurrentShovelTransform);
    ShovelMesh->SetVisibility(true);
    LastBladeTipXY = FVector2D(CurrentShovelTransform.GetLocation().X, CurrentShovelTransform.GetLocation().Y);
    UpdateBladeSnowMesh(true, false);
    OutCameraPos = ShotPawn;
    OutCameraRot = PushView;

    const double TotalNow = ComputeTotalGridVolume() + ComputeTotalParticleVolume() + BladeLoad;
    const bool bConserved = FMath::IsNearlyEqual(TotalNow, InitialTotalVolume, InitialTotalVolume * 0.02);
    const bool bOk = FrontOvercut == 0 && SideOvercut == 0 && UncutInside == 0 && EngageNow > 0.85f &&
        EdgeCrumbleSpawnedTotal >= 8 && PushSpeedScale < 0.52f && PushEffortNow > 0.45f &&
        CleanSpeedScale > 0.96f && CleanEffort < 0.05f && bConserved;
    UE_LOG(LogTemp, Display, TEXT("PEREULKI_SNOW_TRIAL_QA %s hitbox_precision front_overcut=%d side_overcut=%d uncut_inside=%d engage=%.2f edge_crumble=%d active_collapses=%d push_speed=%.2f clean_speed=%.2f preset=%d conserved=%d diff=%.0f"),
        bOk ? TEXT("PASS") : TEXT("FAIL"), FrontOvercut, SideOvercut, UncutInside, EngageNow, EdgeCrumbleSpawnedTotal,
        ActiveEdgeCollapses.Num(), PushSpeedScale, CleanSpeedScale, ActivePresetIndex, bConserved ? 1 : 0, TotalNow - InitialTotalVolume);
    return bOk;
}

bool APereulkiSnowTrial::VerifyEdgeCrumblingLive(FVector& OutCameraPos, FRotator& OutCameraRot)
{
    // Доталкиваем ещё на ~26 см и ловим ЖИВОЙ процесс плавного осыпания края (ActiveEdgeCollapses > 0 + летящие комья с края)!
    const double X = 1260.0;
    const FRotator PushView(-36.f, -90.f, 0.f);
    double CurY = LastPawnXY.Y;
    for (int32 Step = 0; Step < 6; ++Step)
    {
        CurY -= 4.4;
        const FVector PawnPos(X, CurY, GroundAt(FVector2D(X, FMath::Min(CurY, 1185.0))) + 90.0);
        Advance(0.035f, PawnPos, PawnPos + FVector(0, 0, 72.0), PushView, 1.0f, 0.f, 0.f, true, false);
    }

    // Кадр с чуть бокового близкого ракурса на живой рваный край полосы в процессе осыпания!
    const int32 ActiveNow = ActiveEdgeCollapses.Num();
    ScoopAnimProgress = 0.50f;
    UpdateBladeSnowMesh(true, false);

    const FVector CamPos(X + 78.0, CurY - 40.0, GroundAt(FVector2D(X + 78.0, FMath::Min(CurY - 40.0, 1185.0))) + 72.0);
    const FVector LookTarget(X - 2.0, CurY - 120.0, GroundAt(FVector2D(X, FMath::Min(CurY - 120.0, 1185.0))) + 6.0);
    OutCameraPos = CamPos;
    OutCameraRot = (LookTarget - CamPos).Rotation();

    const double TotalNow = ComputeTotalGridVolume() + ComputeTotalParticleVolume() + BladeLoad;
    const bool bConserved = FMath::IsNearlyEqual(TotalNow, InitialTotalVolume, InitialTotalVolume * 0.02);
    const bool bOk = ActivePresetIndex >= 0 && BladeSnowMesh && BladeSnowMesh->IsVisible() &&
        BladeLoad > 12000.0 && ActiveNow >= 3 && EdgeCrumbleSpawnedTotal >= 14 && bConserved;
    UE_LOG(LogTemp, Display, TEXT("PEREULKI_SNOW_TRIAL_QA %s edge_crumbling_live preset=%d active_collapses=%d edge_crumble=%d particles=%d conserved=%d diff=%.0f"),
        bOk ? TEXT("PASS") : TEXT("FAIL"), ActivePresetIndex, ActiveNow, EdgeCrumbleSpawnedTotal, Particles.Num(),
        bConserved ? 1 : 0, TotalNow - InitialTotalVolume);
    return bOk;
}

bool APereulkiSnowTrial::VerifyPresetShowcase(int32 PresetId, float FillFraction, float AnimProgress,
    FVector& OutCameraPos, FRotator& OutCameraRot)
{
    if (PresetId < 0 || PresetId >= ShovelPresets.Num())
    {
        return false;
    }
    const FVector PawnPos = FVector(LastPawnXY.X, LastPawnXY.Y, GroundAt(FVector2D(LastPawnXY.X, FMath::Min(LastPawnXY.Y, 1185.0))) + 90.0);
    const FRotator View(-29.f, -90.f, 0.f);
    const FVector Eye = PawnPos + FVector(0, 0, 72.0);

    // Временный визуальный показ выбранного пресета в чуть приподнятом ракурсе осмотра (без изменения реального объёма!).
    const double SavedLoad = BladeLoad;
    const float SavedSmoothFill = SmoothFillRatio;
    const int32 SavedPreset = ActivePresetIndex;
    const float SavedAnim = ScoopAnimProgress;
    const float SavedLift = ManualLift;

    ManualLift = 0.72f;
    CurrentShovelTransform = ComputeShovelTransform(Eye, View, false, false);
    ShovelMesh->SetWorldTransform(CurrentShovelTransform);
    ShovelMesh->SetVisibility(true);

    const float ClampedFill = FMath::Clamp(FillFraction, 0.12f, 1.0f);
    BladeLoad = BladeCapacity * ClampedFill;
    SmoothFillRatio = ClampedFill;
    ActivePresetIndex = PresetId;
    ScoopAnimProgress = FMath::Clamp(AnimProgress, 0.15f, 1.0f);
    UpdateBladeSnowMesh(true, false);

    // Восстанавливаем числовые поля объёма и подъёма, оставляя собранный меш на кадр скриншота.
    BladeLoad = SavedLoad;
    SmoothFillRatio = SavedSmoothFill;
    ActivePresetIndex = SavedPreset;
    ScoopAnimProgress = SavedAnim;
    ManualLift = SavedLift;

    OutCameraPos = PawnPos;
    OutCameraRot = View;

    const FShovelPreset& P = ShovelPresets[PresetId];
    const bool bOk = BladeSnowMesh && BladeSnowMesh->IsVisible() && P.Pieces.Num() >= 40;
    UE_LOG(LogTemp, Display, TEXT("PEREULKI_SNOW_TRIAL_QA %s preset_showcase id=%d name=%s pieces=%d anim=%.2f"),
        bOk ? TEXT("PASS") : TEXT("FAIL"), P.Id, *P.Name, P.Pieces.Num(), AnimProgress);
    return bOk;
}

bool APereulkiSnowTrial::VerifyBladeFullNoAutoThrow(FVector& OutCameraPos, FRotator& OutCameraRot)
{
    // Доталкиваем до 100% — полный ковш (пресет 8/9: комья + камешки + крошка), автоброска НЕТ!
    const double X = 1260.0;
    const FRotator PushView(-35.f, -90.f, 0.f);
    double CurY = LastPawnXY.Y;
    for (int32 Step = 0; Step < 46; ++Step)
    {
        const double StepDy = IsBladeFull() ? 1.5 : 4.6;
        CurY -= StepDy;
        const FVector PawnPos(X, CurY, GroundAt(FVector2D(X, FMath::Min(CurY, 1185.0))) + 90.0);
        Advance(0.045f, PawnPos, PawnPos + FVector(0, 0, 72.0), PushView, 1.0f, 0.f, 0.f, true, false);
        if (IsBladeFull() && Step > 6)
        {
            break;
        }
    }
    const FVector FullPawn(X, CurY, GroundAt(FVector2D(X, FMath::Min(CurY, 1185.0))) + 90.0);
    for (int32 Extra = 0; Extra < 10; ++Extra)
    {
        Advance(0.045f, FullPawn, FullPawn + FVector(0, 0, 72.0), PushView, 1.0f, 0.f, 0.f, true, false);
    }

    OutCameraPos = FullPawn;
    OutCameraRot = PushView;

    const double TotalNow = ComputeTotalGridVolume() + ComputeTotalParticleVolume() + BladeLoad;
    const bool bConserved = FMath::IsNearlyEqual(TotalNow, InitialTotalVolume, InitialTotalVolume * 0.02);
    const bool bOk = IsBladeFull() && ManualThrowsTotal == 0 && CurrentSpeedScale <= 0.25f &&
        BladeSnowMesh && BladeSnowMesh->IsVisible() && ActivePresetIndex >= 8 && bConserved;
    UE_LOG(LogTemp, Display, TEXT("PEREULKI_SNOW_TRIAL_QA %s blade_full fill=%.0f%% preset=%d blocked_speed=%.2f auto_throws=%d conserved=%d diff=%.0f"),
        bOk ? TEXT("PASS") : TEXT("FAIL"), GetBladeFillRatio() * 100.f, ActivePresetIndex, CurrentSpeedScale, ManualThrowsTotal, bConserved ? 1 : 0, TotalNow - InitialTotalVolume);
    return bOk;
}

bool APereulkiSnowTrial::VerifyLiftedFullScoop(FVector& OutCameraPos, FRotator& OutCameraRot)
{
    // Поднимаем полный ковш мышкой вверх — на поднятой лопате виден пышный полный набор комьев и камешков, автоброска нет!
    const FVector PawnPos(LastPawnXY.X, LastPawnXY.Y, GroundAt(FVector2D(LastPawnXY.X, FMath::Min(LastPawnXY.Y, 1185.0))) + 90.0);
    const FVector Eye = PawnPos + FVector(0, 0, 72.0);
    for (int32 K = 1; K <= 9; ++K)
    {
        const float Pitch = FMath::Lerp(-35.f, -22.f, K / 9.f);
        Advance(0.04f, PawnPos, Eye, FRotator(Pitch, -90.f, 0.f), 0.f, 0.f, 5.5f, false, false);
    }
    const FRotator LiftView(-22.f, -90.f, 0.f);
    for (int32 Settle = 0; Settle < 5; ++Settle)
    {
        Advance(0.04f, PawnPos, Eye, LiftView, 0.f, 0.f, 2.5f, false, false);
    }

    OutCameraPos = PawnPos;
    OutCameraRot = LiftView;

    const double TotalNow = ComputeTotalGridVolume() + ComputeTotalParticleVolume() + BladeLoad;
    const bool bConserved = FMath::IsNearlyEqual(TotalNow, InitialTotalVolume, InitialTotalVolume * 0.02);
    const bool bOk = ManualLift >= 0.72f && IsBladeFull() && ManualThrowsTotal == 0 &&
        BladeSnowMesh && BladeSnowMesh->IsVisible() && ActivePresetIndex >= 8 && bConserved;
    UE_LOG(LogTemp, Display, TEXT("PEREULKI_SNOW_TRIAL_QA %s lifted_full_scoop lift=%.2f fill=%.0f%% smooth_fill=%.0f%% preset=%d auto_throws=%d conserved=%d diff=%.0f"),
        bOk ? TEXT("PASS") : TEXT("FAIL"), ManualLift, GetBladeFillRatio() * 100.f, SmoothFillRatio * 100.f,
        ActivePresetIndex, ManualThrowsTotal, bConserved ? 1 : 0, TotalNow - InitialTotalVolume);
    return bOk;
}

bool APereulkiSnowTrial::VerifyManualLiftThrowLeft(FVector& OutCameraPos, FRotator& OutCameraRot)
{
    const FVector PawnPos(LastPawnXY.X, LastPawnXY.Y, GroundAt(FVector2D(LastPawnXY.X, FMath::Min(LastPawnXY.Y, 1185.0))) + 90.0);
    const FVector Eye = PawnPos + FVector(0, 0, 72.0);
    if (ManualLift < 0.70f)
    {
        for (int32 K = 1; K <= 8; ++K)
        {
            const float Pitch = FMath::Lerp(-35.f, -6.f, K / 8.f);
            Advance(0.04f, PawnPos, Eye, FRotator(Pitch, -90.f, 0.f), 0.f, 0.f, 4.0f, false, false);
        }
    }
    const float LiftPeak = ManualLift;
    const bool bNoThrowOnLiftOnly = (ManualThrowsTotal == 0) && IsBladeFull();

    for (int32 K = 1; K <= 4; ++K)
    {
        const float Yaw = FMath::Lerp(-90.f, -122.f, K / 4.f);
        Advance(0.032f, PawnPos, Eye, FRotator(-14.f, Yaw, 0.f), 0.f, -8.5f, 0.f, false, false);
    }
    const FRotator ThrowView(-18.f, -118.f, 0.f);
    Advance(0.032f, PawnPos, Eye, ThrowView, 0.f, 0.f, 0.f, false, false);

    OutCameraPos = PawnPos;
    OutCameraRot = ThrowView;

    int32 AirborneLeft = 0;
    for (const FSnowParticle& P : Particles)
    {
        if (P.State == EParticleState::Airborne && P.Velocity.X < -25.0)
        {
            ++AirborneLeft;
        }
    }
    const double TotalNow = ComputeTotalGridVolume() + ComputeTotalParticleVolume() + BladeLoad;
    const bool bConserved = FMath::IsNearlyEqual(TotalNow, InitialTotalVolume, InitialTotalVolume * 0.02);
    const bool bOk = bNoThrowOnLiftOnly && LiftPeak >= 0.65f && ManualThrowsTotal == 1 &&
        BladeLoad < 1.0 && ActivePresetIndex == -1 && AirborneLeft >= 35 && bConserved;
    UE_LOG(LogTemp, Display, TEXT("PEREULKI_SNOW_TRIAL_QA %s manual_throw_left lift=%.2f throws=%d blade_after=%.0f airborne_left=%d conserved=%d diff=%.0f"),
        bOk ? TEXT("PASS") : TEXT("FAIL"), LiftPeak, ManualThrowsTotal, BladeLoad, AirborneLeft, bConserved ? 1 : 0, TotalNow - InitialTotalVolume);
    return bOk;
}

bool APereulkiSnowTrial::VerifyWalkBobStep(int32 StepIndex, FVector& OutPawnPos, FRotator& OutViewRot,
    float& OutStepDistCm, float& OutSpeedScale, float& OutEffort, float& OutEffortPhase)
{
    // Серия из 4 последовательных фаз шага при толкании лопаты в снег на соседней полосе (X=1346):
    // шаг короче (76 см цикл = 38 см/шаг), покачивание тяжелее, снег постепенно заезжает на ковш!
    const double LaneX = 1346.0;
    const FRotator WalkView(-35.f, -90.f, 0.f);
    if (StepIndex == 0)
    {
        // Сброс броска, заход внутрь соседней нетронутой полосы (сразу после входа задней стенки ковша в полосу).
        TossTimer = TossDuration + 0.1f;
        ManualLift = 0.f;
        bHasSmoothedShovel = false;
        const FVector StartP(LaneX, 1266.0, GroundAt(FVector2D(LaneX, 1185.0)) + 90.0);
        for (int32 W = 0; W < 4; ++W)
        {
            Advance(0.045f, StartP, StartP + FVector(0, 0, 72.0), WalkView, 0.f, 0.f, 0.f, true, false);
        }
        for (int32 Entry = 1; Entry <= 5; ++Entry)
        {
            const double EY = 1266.0 - Entry * 4.4;
            const FVector EP(LaneX, EY, GroundAt(FVector2D(LaneX, FMath::Min(EY, 1185.0))) + 90.0);
            Advance(0.045f, EP, EP + FVector(0, 0, 72.0), WalkView, 1.0f, 0.f, 0.f, true, false);
        }
    }

    // Каждый кадр серии продвигает игрока на 19 см (четверть укороченного цикла 76 см: левый шаг -> упор -> правый шаг -> упор!).
    const double BaseY = 1244.0 - StepIndex * 19.0;
    double CurY = BaseY;
    for (int32 Sub = 0; Sub < 5; ++Sub)
    {
        CurY = BaseY - (Sub + 1) * (19.0 / 5.0);
        const FVector PawnPos(LaneX, CurY, GroundAt(FVector2D(LaneX, FMath::Min(CurY, 1185.0))) + 90.0);
        Advance(0.045f, PawnPos, PawnPos + FVector(0, 0, 72.0), WalkView, 1.0f, 0.f, 0.f, true, false);
    }

    OutPawnPos = FVector(LaneX, CurY, GroundAt(FVector2D(LaneX, FMath::Min(CurY, 1185.0))) + 90.0);
    OutViewRot = WalkView;
    OutStepDistCm = 19.0f;
    OutSpeedScale = CurrentSpeedScale;
    OutEffort = CurrentPushEffort;
    OutEffortPhase = EffortPhase;

    const bool bOk = CurrentSpeedScale < 0.65f && CurrentPushEffort > 0.35f &&
        BladeSnowMesh && BladeSnowMesh->IsVisible() && SmoothFillRatio > 0.05f;
    UE_LOG(LogTemp, Display, TEXT("PEREULKI_SNOW_TRIAL_QA %s walk_bob_step_%d y=%.1f speed=%.2f effort=%.2f smooth_fill=%.0f%% raw_fill=%.0f%%"),
        bOk ? TEXT("PASS") : TEXT("FAIL"), StepIndex + 1, CurY, CurrentSpeedScale, CurrentPushEffort,
        SmoothFillRatio * 100.f, GetBladeFillRatio() * 100.f);
    return bOk;
}

bool APereulkiSnowTrial::VerifyGrowingLeftPile()
{
    const float LeftRiseBefore = MaxSideRise(-1);
    const FRotator PushView(-34.f, -90.f, 0.f);

    // Проходы шагом 35 см под точную ширину ковша 37.16 см!
    for (const double LaneX : { 1146.0, 1181.0, 1216.0, 1251.0, 1286.0, 1321.0, 1356.0, 1391.0, 1426.0, 1456.0 })
    {
        const FVector StartPawn(LaneX, 1266.0, GroundAt(FVector2D(LaneX, 1180.0)) + 90.0);
        for (int32 W = 0; W < 4; ++W)
        {
            Advance(0.045f, StartPawn, StartPawn + FVector(0, 0, 72.0), PushView, 0.f, 0.f, 0.f, false, false);
        }

        for (int32 Step = 0; Step <= 64; ++Step)
        {
            const double PawnY = 1266.0 - Step * 6.0;
            if (PawnY < 884.0)
            {
                break;
            }
            const FVector PawnPos(LaneX, PawnY, GroundAt(FVector2D(LaneX, FMath::Min(PawnY, 1185.0))) + 90.0);
            const FVector Eye = PawnPos + FVector(0, 0, 72.0);
            Advance(0.045f, PawnPos, Eye, PushView, 1.0f, 0.f, 0.f, true, false);

            if (IsBladeFull())
            {
                for (int32 L = 1; L <= 6; ++L)
                {
                    Advance(0.04f, PawnPos, Eye, FRotator(FMath::Lerp(-34.f, -2.f, L / 6.f), -90.f, 0.f), 0.f, 0.f, 4.0f, false, false);
                }
                for (int32 S = 1; S <= 4; ++S)
                {
                    Advance(0.035f, PawnPos, Eye, FRotator(-2.f, FMath::Lerp(-90.f, -122.f, S / 4.f), 0.f), 0.f, -8.5f, 0.f, false, false);
                }
                for (int32 R = 0; R < 11; ++R)
                {
                    Advance(0.04f, PawnPos, Eye, PushView, 0.f, 0.f, 0.f, false, false);
                }
                // Опускаем лопату обратно в точку остановки перед продолжением хода, чтобы не перешагивать 6 см полосы!
                Advance(0.04f, PawnPos, Eye, PushView, 1.0f, 0.f, 0.f, true, false);
            }
        }

        if (BladeLoad >= MinManualThrowLoad)
        {
            const FVector EndPawn(LaneX, 905.0, GroundAt(FVector2D(LaneX, 905.0)) + 90.0);
            const FVector EndEye = EndPawn + FVector(0, 0, 72.0);
            for (int32 L = 1; L <= 6; ++L)
            {
                Advance(0.04f, EndPawn, EndEye, FRotator(FMath::Lerp(-34.f, -2.f, L / 6.f), -90.f, 0.f), 0.f, 0.f, 4.0f, false, false);
            }
            for (int32 S = 1; S <= 4; ++S)
            {
                Advance(0.035f, EndPawn, EndEye, FRotator(-2.f, FMath::Lerp(-90.f, -122.f, S / 4.f), 0.f), 0.f, -8.5f, 0.f, false, false);
            }
        }
    }

    const FVector WatchPos(1300.0, 1200.0, GroundAt(FVector2D(1300.0, 1180.0)) + 90.0);
    for (int32 Settle = 0; Settle < 40; ++Settle)
    {
        Advance(0.04f, WatchPos, WatchPos + FVector(0, 0, 72.0), PushView, 0.f, 0.f, 0.f, false, false);
    }

    HideTool();
    const float LeftRiseAfter = MaxSideRise(-1);
    const double TotalNow = ComputeTotalGridVolume() + ComputeTotalParticleVolume() + BladeLoad;
    const bool bConserved = FMath::IsNearlyEqual(TotalNow, InitialTotalVolume, InitialTotalVolume * 0.025);
    const double ClearedFraction = 1.0 - (ClearableRemainingVolume / FMath::Max(1.0, InitialClearableVolume));
    int32 LeftPileParticles = 0;
    int32 StripParticles = 0;
    for (const FSnowParticle& P : Particles)
    {
        if (P.State == EParticleState::RestingInPile && P.Position.X < StripCenter.X)
        {
            ++LeftPileParticles;
        }
        else if (P.State == EParticleState::RestingOnStrip)
        {
            ++StripParticles;
        }
    }

    const bool bOk = LeftRiseAfter > LeftRiseBefore + 10.0f && LeftPileParticles >= 120 &&
        ClearedFraction > 0.72 && ManualThrowsTotal >= 10 && Particles.Num() <= MaxActiveParticles &&
        bConserved && Burst && !Burst->IsVisible() && Burst->GetCollisionEnabled() == ECollisionEnabled::NoCollision;
    UE_LOG(LogTemp, Display, TEXT("PEREULKI_SNOW_TRIAL_QA %s growing_pile cleared=%.1f%% left=%.1f->%.1fcm pile_pieces=%d strip_pieces=%d edge_crumble=%d throws=%d compacted=%d conserved=%d"),
        bOk ? TEXT("PASS") : TEXT("FAIL"), ClearedFraction * 100.0, LeftRiseBefore, LeftRiseAfter,
        LeftPileParticles, StripParticles, EdgeCrumbleSpawnedTotal, ManualThrowsTotal, ParticlesCompactedTotal, bConserved ? 1 : 0);
    return bOk;
}
#endif
