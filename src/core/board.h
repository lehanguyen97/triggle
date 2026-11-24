#pragma once
#include <cstdint>
#include <vector>
#include <unordered_map>
#include <map>
#include <set>

// M0 port of triggle/game/board.go — pure logic, no GPU includes.
struct Vec3 { float x,y,z; };
struct Peg { int q,r; Vec3 pos; };
struct Edge { int a,b; bool operator<(Edge const& o) const { return a<o.a || (a==o.a && b<o.b); } };
inline Edge MakeEdge(int a,int b){ return a<b ? Edge{a,b} : Edge{b,a}; }
struct Line { int pegs[4]; };
struct Triangle { int pegs[3]; int owner=-1; };
struct Board {
  std::vector<Peg> pegs;
  std::unordered_map<int64_t,int> index; // key=(int64)q<<32|r
  std::vector<Line> lines;
  std::vector<Triangle> tris;
  std::vector<Line> bands;
  std::map<Edge,int> edges;
  std::set<int> usedPegs;
  int numPlayers=2, cur=0; int scores[4]={};
  int pegAt(int q,int r) const;
  const Line* findLine(int a,int b) const;
  bool canPlace(const Line&) const;
  int placeBand(const Line&); // returns newly claimed count
};
Board NewBoard(int n);
float RaySphere(const Vec3& o,const Vec3& d,const Vec3& c,float rad); // -1 miss
int PickPeg(const Board&,const Vec3& o,const Vec3& d,float radiusScale=2.5f);
