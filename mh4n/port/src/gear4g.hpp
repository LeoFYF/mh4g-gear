#pragma once
#include <sstream>
#include <vector>
#include <string>
#include <map>
#include <set>
#include <tuple>
namespace gear4g {
struct Item {
 int type,id,model;
 char sex;
 std::string slot,name;
};
class Index {
 using Key=std::tuple<int,int,char>;
 std::map<Key,Item> rows;
public:
 bool load(std::istream& src){
  decltype(rows) tmp;
  const char* slots[]={"","body","arm","wst","leg","helm","","two","one","ham","lan","lbg","hbg","swo","axe","gun","bow","sou","hue","rod","gaxe"};
  std::string line;
  while(std::getline(src,line)){
   if(!line.empty() && line.back()=='\r')line.pop_back();
   std::istringstream in(line);
   Item v{};
   if(!(in>>v.type>>v.id>>v.sex>>v.slot>>v.model)||in.get()!='\t'||!std::getline(in,v.name)||v.name.empty())return false;
   if(v.type<1||v.type>20||v.type==6||v.id<1||v.id>986||v.model<1||v.model>999)return false;
   if(v.type<6?(v.sex!='m'&&v.sex!='f'):v.sex!='*')return false;
   if(v.slot!=(v.type<6?std::string(1,v.sex)+"_":"")+slots[v.type])return false;
   if(!tmp.emplace(Key{v.type,v.id,v.sex},v).second)return false;
  }
  if(!src.eof()||tmp.size()!=11538)return false;
  rows.swap(tmp);
  return true;
 }
 const Item* current(int type,int id,char sex)const{
  auto it=rows.find(Key{type,id,type>6?'*':sex});
  return it==rows.end()?nullptr:&it->second;
 }
 std::vector<const Item*> search(int type,int id,char sex,const std::string& q,bool unique=true)const{
  std::vector<const Item*> result;
  auto base=current(type,id,sex);
  if(!base)return result;
  return byAppearance(*base,q,unique);
 }
 std::vector<const Item*> byAppearance(const Item& source,const std::string&q,bool unique=true)const{
  auto base=&source; int type=source.type; std::vector<const Item*> result;
  std::set<int> seen;
  for(auto it=rows.lower_bound(Key{type,0,0});it!=rows.end()&&it->second.type==type;++it){
   auto& v=it->second;
   if(v.sex!=base->sex||v.model==base->model||v.name.find(q)==std::string::npos)continue;
   if(!unique||seen.insert(v.model).second)result.push_back(&v);
  }
  return result;
 }
};
}
