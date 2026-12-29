#pragma once
// CPU reference renderer for small, screen-facing portraits. No engine or model server required.
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <vector>

namespace CompanionPortrait
{
struct Vector
{
    float X, Y, Z;
    void Add(const Vector& D, float Weight) { X += D.X * Weight; Y += D.Y * Weight; Z += D.Z * Weight; }
};

struct Point
{
    Vector Center, Basis[3];
    std::array<Vector,12> Deltas{};
    float R,G,B,Opacity;
};

struct Projection
{
    float X,Y,Z,XX,XY,YY;
    int Index;
};

class Renderer
{
    std::vector<Point> Points;
    std::vector<Projection> DrawList;
    std::array<float,1025> Falloff{};
    static uint32_t Word(const uint8_t* P)
    {
        return uint32_t(P[0]) | (uint32_t(P[1])<<8) | (uint32_t(P[2])<<16) | (uint32_t(P[3])<<24);
    }
    static bool ReadVector(const uint8_t* P, Vector& V, float Bound)
    {
        static_assert(sizeof(Vector)==12, "Float32 triplet expected");
        const uint32_t Bits[3]={Word(P),Word(P+4),Word(P+8)};
        // Reject NaNs and infinities even when the game builds with fast floating point.
        for (auto B: Bits) if ((B & 0x7f800000u)==0x7f800000u) return false;
        std::memcpy(&V,Bits,12);
        return std::abs(V.X)<=Bound && std::abs(V.Y)<=Bound && std::abs(V.Z)<=Bound;
    }
public:
    static constexpr int Width=320, Height=352;
    bool Load(const uint8_t* Cloud, size_t Bytes, const uint8_t* Rig, size_t Size)
    {
        Points.clear();
        if (!Cloud || !Rig || !Bytes || Bytes%32 || Bytes/32>50000 || Size<56 ||
            Word(Rig)!=0xff324643 || Word(Rig+4)!=Bytes/32) return false;
        std::vector<Point> Parsed(Bytes/32);
        for (auto& P : Parsed)
        {
            Vector S;
            if (!ReadVector(Cloud,P.Center,3.f) || !ReadVector(Cloud+12,S,.03f) ||
                S.X<0 || S.Y<0 || S.Z<0) return false;
            const float W=Cloud[28]-128, X=Cloud[29]-128, Y=Cloud[30]-128, Z=Cloud[31]-128;
            const float Norm=W*W+X*X+Y*Y+Z*Z;
            if (Norm<1) return false;
            const float Q=2/Norm;
            P.Basis[0]={S.X*(1-Q*(Y*Y+Z*Z)),S.X*Q*(X*Y+W*Z),S.X*Q*(X*Z-W*Y)};
            P.Basis[1]={S.Y*Q*(X*Y-W*Z),S.Y*(1-Q*(X*X+Z*Z)),S.Y*Q*(Y*Z+W*X)};
            P.Basis[2]={S.Z*Q*(X*Z+W*Y),S.Z*Q*(Y*Z-W*X),S.Z*(1-Q*(X*X+Y*Y))};
            P.R=Cloud[24]; P.G=Cloud[25]; P.B=Cloud[26]; P.Opacity=Cloud[27]/255.f;
            Cloud+=32;
        }
        // CF2 fields are sparse, strictly increasing uint16 indices and three float32 deltas.
        size_t Offset=8;
        for (int Channel=0;Channel<12;Channel++)
        {
            if (Size-Offset<4) return false;
            const uint32_t Rows=Word(Rig+Offset);
            Offset+=4;
            if (Rows>Parsed.size() || Rows>(Size-Offset)/14) return false;
            int Prev=-1;
            for (uint32_t Row=0;Row<Rows;Row++,Offset+=14)
            {
                const int Id=Rig[Offset]+256*Rig[Offset+1];
                if (Id<=Prev || size_t(Id)>=Parsed.size() ||
                    !ReadVector(Rig+Offset+2,Parsed[Id].Deltas[Channel],.25f)) return false;
                Prev=Id;
            }
        }
        if (Offset!=Size) return false;
        Points.swap(Parsed);
        DrawList.reserve(Points.size());
        for (int I=0;I<=1024;I++) Falloff[I]=std::exp(-4.5f*I/1024);
        return true;
    }
    // Caller owns the opaque, sRGB BGRA buffer until its render command completes.
    void Draw(uint8_t* Pixels, float Time, float Jaw, float Blink)
    {
        const float Turn=.09f*std::sin(.81f*Time);
        const float C=std::cos(Turn), S=std::sin(Turn);
        const float Gaze=.25f*std::sin(Time*1.19f);
        const float Weights[12]={std::clamp(Jaw,0.f,1.f),Blink,.17f+.09f*std::sin(Time*1.2f),
            0,0,0,0,0,std::max(Gaze,0.f),std::max(-Gaze,0.f),.04f,0};
        constexpr float Scale=Height/.324f;
        DrawList.clear();
        for (int I=0;I<int(Points.size());I++)
        {
            const auto& P=Points[I];
            if (P.Opacity<.003f) continue;
            Vector V=P.Center;
            for (int J=0;J<12;J++) if (Weights[J]!=0) V.Add(P.Deltas[J],Weights[J]);
            Projection D{Width*.5f+(V.X*C+(V.Z-.04f)*S)*Scale,(1.845f-V.Y)*Scale+1.6f*std::sin(Time*1.55f),
                         V.Z*C-V.X*S,.30f,0,.30f,I};
            // Orthographic projection of the rotated three-axis covariance, plus pixel reconstruction.
            for (auto Axis:P.Basis)
            {
                const float U=(Axis.X*C+Axis.Z*S)*Scale, V2=-Axis.Y*Scale;
                D.XX+=U*U; D.XY+=U*V2; D.YY+=V2*V2;
            }
            DrawList.push_back(D);
        }
        std::sort(DrawList.begin(),DrawList.end(),[](const Projection& A,const Projection& B)
          { return A.Z==B.Z ? A.Index<B.Index : A.Z<B.Z; });
        for (int Y=0;Y<Height;Y++)
        {
            auto* Out=Pixels+4*Width*Y;
            for (int X=0;X<Width;X++,Out+=4)
            {
                const int Light=std::max(0,36-((X-122)*(X-122)+(Y-125)*(Y-125))/1600);
                Out[0]=43+Light; Out[1]=38+Light; Out[2]=13+Light/2; Out[3]=255;
            }
        }
        for (const Projection& D:DrawList)
        {
            const auto& P=Points[D.Index];
            const float HalfX=3*std::sqrt(D.XX),HalfY=3*std::sqrt(D.YY);
            const float K=(1024.f/9.f)/(D.XX*D.YY-D.XY*D.XY);
            const int X0=std::max(0,int(D.X-HalfX)), X1=std::min(Width-1,int(D.X+HalfX));
            if (X0>X1) continue;
            const int Y1=std::min(Height-1,int(D.Y+HalfY));
            for (int Y=std::max(0,int(D.Y-HalfY));Y<=Y1;Y++)
            {
                const float DY=Y+.5f-D.Y;
                const float Cross=-2*D.XY*DY, Vertical=D.XX*DY*DY;
                auto* Pixel=Pixels+4*(Y*Width+X0);
                for (int X=X0;X<=X1;X++,Pixel+=4)
                {
                    const float DX=X+.5f-D.X;
                    const float Dist=((D.YY*DX+Cross)*DX+Vertical)*K;
                    if (Dist>=1024 || Dist<0) continue;
                    const float A=P.Opacity*Falloff[int(Dist)];
                    Pixel[0]=uint8_t(Pixel[0]+(P.B-Pixel[0])*A+.5f);
                    Pixel[1]=uint8_t(Pixel[1]+(P.G-Pixel[1])*A+.5f);
                    Pixel[2]=uint8_t(Pixel[2]+(P.R-Pixel[2])*A+.5f);
                }
            }
        }
    }
};
}
