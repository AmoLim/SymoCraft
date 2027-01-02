// SPDX-License-Identifier: Apache-2.0
#include "inventory_ui.h"
#include "demo_overlay.h"
#include <algorithm>
#include <cmath>
#include <cctype>
#include <string_view>

namespace SymoCraft::Application::Detail {
    namespace {
        using Color = unsigned;
        constexpr Color paper = 0xf7f1e1, white = 0xfffef7, ink = 0x443d32, muted = 0x716d5d;
        constexpr Color forest = 0x254930, green = 0x378262, gold = 0xffc353, red = 0xb34530;
        Box Inset(Box box, float n) { return {box.x+n,box.y+n,box.w-2*n,box.h-2*n}; }

        // Original 12-pixel sprites. Rows share a compact palette with the HUD.
        using Art = std::array<std::string_view, 12>;
        Art Sprite(std::string_view id) {
            if (id == "seed") return {
                "            ", "       gGG  ", "   GG gGGg  ", "   gGgGg    ",
                "     gG     ", "   YY g  Y  ", "  YYo   YYo ", "  oo  Y oo  ",
                "     YYo    ", "     oo     ", "            ", "            "};
            if (id == "fruit") return {
                "      b GG  ", "     b GGg  ", "     bg     ", "  rRRrRRRr  ",
                " rRWWRRRRRr ", " rRWRRRRRRr ", " rRRRRRRRRr ", " rRRRRRRRrr ",
                "  rRRRRRrr  ", "  rrRRRrrr  ", "   rr  rr   ", "            "};
            if (id == "stick") return {
                "            ", "         Y  ", "        Yob ", "     o Yob  ",
                "     bYob   ", "     Yob    ", "    Yob     ", "   Yob      ",
                "  Yob       ", " Yob        ", " ob         ", "            "};
            if (id == "oak_planks") return {
                "            ", "            ", "  YYYYYYYYY ", " YoYYooooob ",
                " oooooYooob ", " bbbbbbbbb  ", "  YYYYYYYYY ", " YoooooYYob ",
                " ooYoooooob ", " bbbbbbbbb  ", "            ", "            "};
            if (id == "birch_planks") return {
                "            ", "  WWWWWWWWW ", " WpppWWpppY ", " ppYpppppYp ",
                " YYYYYYYYY  ", "  WWWWWWWWW ", " WpWppppWpp ", " ppYppYpppY ",
                " YYYYYYYYY  ", "  WWWWWWWWW ", " ppYppppYpp ", "            "};
            if (id == "stone") return {
                "            ", "            ", "   wwwwww   ", "  wSSwwSSs  ",
                " wSSSSSSSSs ", " SSSSSSssSs ", " SSSSssSSss ", " SSssSSSsss ",
                " sSSSSssss  ", "  sssssss   ", "            ", "            "};
            if (id == "cobblestone") return {
                "            ", "  www www   ", " wSSs wSSSs ", " ssss sssss ",
                "  ww wwww s ", " wSs SSSs w ", " sss ssss s ", " wwww ww ww ",
                " wSSs Ss Ss ", " ssss ss ss ", "  ssssssss  ", "            "};
            if (id == "sand") return {
                "            ", "  WWWWWWWW  ", " WpppppWppY ", " pppYpppppY ",
                " ppWWppYppY ", " pppppppppY ", " ppYppppWpY ", " pppppYpppY ",
                " ppWppppppY ", " YppppYppYY ", "  YYYYYYYY  ", "            "};
            if (id == "dirt") return {
                "            ", "  oooooooo  ", " ooboooYooo ", " boooobooob ",
                " oboobboobb ", " oooobooobb ", " boboooobob ", " bbooobboob ",
                " obbobboobb ", " boobbbobbb ", "  bbbbbbbb  ", "            "};
            if (id == "grass_block") return {
                "            ", "  GGGGGGGG  ", " GGGgGGGGgG ", " gGGgggGGgg ",
                " gggoGggggg ", " ogboogooGb ", " boboooobob ", " bbooobboob ",
                " obbobboobb ", " boobbbobbb ", "  bbbbbbbb  ", "            "};
            if (id == "oak_log") return {
                "            ", "  bbbbbbbb  ", " boooooooob ", " boYYYYYYob ",
                " boYooooYob ", " boYoYYoYob ", " boYoYYoYob ", " boYooooYob ",
                " boYYYYYYob ", " boooooooob ", "  bbbbbbbb  ", "            "};
            if (id == "oak_leaves") return {
                "            ", "    GGG GG  ", "   GGGgGGGG ", " GGGgGGggGg ",
                " GGggggGGg  ", " ggGGgbgggg ", "  GGgbggGgg ", " gggbggGGg  ",
                "  gbgGgggg  ", "  bggg gg   ", " b          ", "            "};
            if (id == "wood") return {
                "            ", "       b o  ", "     ooobbo ", "    obbooob ",
                "   oobbbob  ", "  oobbboo   ", " ooobboob   ", " Yobboob    ",
                " oYbooob    ", "  ooYob     ", "   bob      ", "            "};
            if (id == "oak_seed") return {
                "            ", "     b  GG  ", "    b GGGg  ", "   obogg    ",
                "  bbbbbbb   ", " booooooob  ", " bbbbbbbbb  ", "  oYooooo   ",
                "  oYoooob   ", "   oooob    ", "    obb     ", "            "};
            if (id == "chest") return {
                "            ", "  oooooooo  ", " YYYoYYoYYY ", " YooooooooY ",
                " oooowwoooo ", " bbbbSSbbbb ", " oooowwoooo ", " YobooooYoY ",
                " YooooooooY ", " oooooooooo ", " bbbbbbbbbb ", "            "};
            if (id == "furnace") return {
                "            ", " wwwwwwwwww ", " wSSsSSsSSw ", " SssssssssS ",
                " Ss      sS ", " ss SSss ss ", " wSSSSSSSSw ", " Ss   o  sS ",
                " Ss RoYo sS ", " ssroYYorss ", " SSSSSSSSSS ", "            "};
            if (id == "pack") return {
                "    oooo    ", "   o    o   ", "  GGGGGGGG  ", " GggggggggG ",
                " GgYggggYgG ", "  gYggggYg  ", " gggGGGGggg ", " GgGggggGgG ",
                " GgGgYYgGgG ", " ggGggggGgg ", "  gggggggg  ", "            "};
            if (id == "belt") return {
                "            ", "            ", "            ", "    YYYY    ",
                " oooYbbYooo ", " bbbYoYYbbb ", " booYbbYoob ", "    YYYY    ",
                "            ", "            ", "            ", "            "};
            return {"", "    WWWW", "   W    W", "        W", "       W", "     WW", "     W", "", "     W"};
        }
        Color Pigment(char value) {
            switch (value) {
            case 'g': return 0x36886a; case 'G': return 0x90db78;
            case 'r': return 0xb33d4e; case 'R': return 0xff6a56;
            case 'p': return 0xefd39b;
            case 'Y': return gold; case 'o': return 0xd78947; case 'b': return 0x864737;
            case 's': return 0x516578; case 'S': return 0x94a6b5; case 'w': return 0xd5e4e8;
            default: return white;
            }
        }

        struct Canvas {
            CharacterMeshData mesh;
            float depth = .02f;
            void Fill(Box b, Color rgb) {
                const float l = std::round(b.x), t = std::round(b.y);
                const float r = std::round(b.x+b.w), bottom = std::round(b.y+b.h);
                if (r <= l || bottom <= t) return;
                // One screen-space batch. Successive layers are closer than
                // earlier ones even when the world depth buffer is populated.
                depth -= .0000002f;
                const glm::vec3 p[]{{l,t,depth},{r,t,depth},{r,bottom,depth},{l,bottom,depth}};
                const glm::vec3 color{(rgb >> 16)/255.f, ((rgb >> 8)&255)/255.f, (rgb&255)/255.f};
                static const auto normal = glm::normalize(glm::vec3(.4f, 1.f, .7f));
                for (int i : {0,1,2,0,2,3,2,1,0,3,2,0}) mesh.vertices.push_back({p[i],normal,color});
            }
            void Frame(Box b, Color c, float line) {
                Fill({b.x,b.y,b.w,line},c); Fill({b.x,b.y+b.h-line,b.w,line},c);
                Fill({b.x,b.y,line,b.h},c); Fill({b.x+b.w-line,b.y,line,b.h},c);
            }
            void Text(std::string_view text, float x, float y, float scale, Color color) {
                for (char ch : text) {
                    auto rows = BitmapPattern(ch);
                    for (int row=0; row<7; ++row) for (int col=0; col<5;) {
                        if (!(rows[row] & (16 >> col))) { ++col; continue; }
                        const int start = col++;
                        while (col<5 && (rows[row] & (16 >> col))) ++col;
                        Fill({x+start*scale,y+row*scale,(col-start)*scale,scale},color);
                    }
                    x += 6*scale;
                }
            }
            void Icon(std::string_view id, Box box, bool rotate, bool dim = false) {
                const auto art = Sprite(id);
                const float step = std::min(box.w,box.h)/12;
                const float x = box.x+(box.w-12*step)/2, y = box.y+(box.h-12*step)/2;
                const float line = std::max(1.f,std::round(step*.38f));
                // Draw the entire silhouette before filling the color runs so
                // interior pixels never acquire seams at fractional DPI scales.
                for (bool outline : {true,false}) for (int row=0; row<12; ++row) {
                    const auto pixels = art[row];
                    for (int col=0; col<int(pixels.size());) {
                        const int start = col;
                        const auto color = pixels[col++];
                        while (col<int(pixels.size()) && pixels[col]==color) ++col;
                        if (color==' ') continue;
                        const Box run = rotate ? Box{x+(11-row)*step,y+start*step,step,(col-start)*step}
                                               : Box{x+start*step,y+row*step,(col-start)*step,step};
                        if (outline) {
                            auto shadow = Inset(run,-line);
                            shadow.h += line;
                            Fill(shadow,dim ? muted : ink);
                        } else {
                            const Color rgb = Pigment(color);
                            // Retain the details of the proposed item in the faded preview.
                            Fill(run, dim ? ((rgb & 0xfefefe) >> 1) + ((paper & 0xfefefe) >> 1) : rgb);
                        }
                    }
                }
            }
            void Count(Box b, std::uint64_t count, float unit) {
                const auto digits = std::to_string(count);
                const auto length = static_cast<float>(digits.size());
                const float scale = std::min(std::max(1.f,std::round(2*unit)), (b.w-8*unit)/(6*length));
                const float x = b.x+b.w-(length*6-1)*scale, y = b.y+b.h-7*scale;
                const float line = std::max(1.f,std::round(unit*1.4f));
                for (int dx : {-1,1}) for (int dy : {-1,1})
                    Text(digits,x+dx*line,y+dy*line,scale,paper);
                Text(digits,x,y,scale,ink);
            }
            void Cut(Box b, float corner, Color color) {
                Fill({b.x+corner,b.y,b.w-2*corner,b.h},color);
                Fill({b.x,b.y+corner,b.w,b.h-2*corner},color);
                Fill(Inset(b,corner/2),color);
            }
            void Panel(Box b, float u) {
                Cut({b.x,b.y+4*u,b.w,b.h},9*u,0x554735);
                Cut(b,9*u,ink);
                Cut(Inset(b,2*u),8*u,0xcbbda3);
                b.h -= 4*u;
                Cut(Inset(b,2*u),7*u,0xfffdf2);
                Cut(Inset(b,5*u),5*u,paper);
            }
            void Slot(Box b, float u, Color color) {
                Cut(b,3*u,0xfffcf1);
                b.h -= 2*u;
                Cut(b,3*u,0xb8b19f);
                b.y += 2*u;
                b.h -= u;
                Cut(Inset(b,1.4f*u),2*u,color);
            }
        };
    }

    std::optional<ItemTooltip> DescribeItem(const InventoryLayout& l, const InventoryView& view,
                                            const Simulation::InventoryConfig& config) {
        if (!view.open || view.drag || !view.inventory.player || l.unit<=0) return {};
        const auto& player = *view.inventory.player;
        const auto at = view.hover;
        Box anchor;
        std::string_view id;
        std::string amount;
        bool rotated = false;
        if (at.region==Region::Grid) {
            const auto* stack = Simulation::StackAt(config,player,at.cell);
            if (!stack) return {};
            id = stack->item.id;
            amount = "STACK " + std::to_string(stack->item.quantity);
            anchor = l.Cells(at.cell);
            rotated = stack->rotated;
        } else if (at.region==Region::Gear) {
            id = player.equipment.at(at.index);
            anchor = l.gear.at(at.index);
            amount = "EQUIPPED 1";
        } else if (at.region==Region::Hotbar && at.index>=0 && at.index<player.unlocked) {
            id = player.bindings.at(at.index);
            amount = "TOTAL " + std::to_string(view.inventory.stock.Count(id));
            anchor = l.hotbar.at(at.index);
        } else return {};
        const auto* item = config.Find(id);
        if (!item) return {};
        const auto label = [](std::string value) {
            for (auto& c : value) c = c=='_' ? ' ' : char(std::toupper(static_cast<unsigned char>(c)));
            return value;
        };
        ItemTooltip tip;
        tip.lines = {label(item->id), amount + "   LIMIT " + std::to_string(item->stack_limit),
                     "SIZE " + std::to_string(rotated ? item->height : item->width) + " X " +
                     std::to_string(rotated ? item->width : item->height),
                     item->rotatable ? "ROTATION YES" : "ROTATION NO",
                     item->PlacementBlock() ? "PLACES " + label(item->block_placer->block) : "CANNOT PLACE"};
        float columns = 0;
        for (const auto& line : tip.lines) columns = std::max(columns,float(line.size()));
        const float gap = 7*l.unit;
        const float right = anchor.x+anchor.w;
        const bool left = l.screen_w-right < anchor.x;
        const float available = (left ? anchor.x : l.screen_w-right)-2*gap;
        tip.scale = std::min({std::max(1.f,std::round(2*l.unit)),available/(6*columns+14),
                              (l.screen_h-2*gap)/65});
        if (tip.scale<=0) return {};
        const float w = (6*columns+14)*tip.scale, h = 65*tip.scale;
        tip.bounds = {left ? anchor.x-gap-w : right+gap,
                      std::clamp(anchor.y+(anchor.h-h)/2,gap,l.screen_h-h-gap),w,h};
        return tip;
    }

    CharacterMeshData DrawInventory(const InventoryLayout& l, const InventoryView& view,
                                    const Simulation::InventoryConfig& config) {
        Canvas c;
        c.mesh.vertices.reserve(view.open ? 36000 : 6000);
        const auto& stock = view.inventory.stock;
        const auto& player = *view.inventory.player;
        const float u = l.unit;
        const auto hover = view.hover;
        const auto& drag = view.drag;
        const auto preview = view.preview == Simulation::InventoryError::None ? green : red;
        if (view.open) {
            const auto p = l.panel;
            c.Panel(p,u);
            const auto button = l.sort;
            c.Cut(button,5*u,0x375b48);
            c.Cut(Inset(button,2*u),4*u,0x518969);
            auto face = Inset(button,2*u);
            face.h -= 3*u;
            c.Cut(face,3*u,0xc4e6ad);
            face.y += 2*u;
            face.h -= 2*u;
            c.Cut(face,3*u,hover.region==Region::Sort ? 0xb8dda2 : 0x94c18a);
            for (int i=0; i<3; ++i)
                c.Fill({button.x+17*u,button.y+(12+6*i)*u,(21-5*i)*u,3*u},forest);
            c.Text("SORT",button.x+49*u,button.y+12*u,2.25f*u,forest);
            for (int i=0; i<2; ++i) {
                const Box b = l.gear[i];
                const bool focus = hover.region==Region::Gear && hover.index==i;
                const auto& id = player.equipment[i];
                c.Slot(b,u,id.empty() ? 0xe3e3d3 : 0xd9e5c7);
                if (focus) c.Frame(Inset(b,2*u),drag ? preview : green,3*u);
                const float size = std::min(b.h-36*u,80*u);
                const float center = b.y + b.h/2;
                c.Icon(id.empty() ? (i ? "belt" : "pack") : id,
                       {b.x+(b.w-size)/2,center-size/2-12*u,size,size},false,id.empty());
                c.Text(i ? "WAIST" : "BACK",b.x+(i ? 31 : 37)*u,center+size/2-5*u,2*u,id.empty() ? muted : forest);
            }
            c.Fill({p.x+154*u,l.grid.y+2*u,2*u,l.grid.h-4*u},0xd4c9b1);
            for (int row=0; row<player.rows; ++row) for (int col=0; col<player.columns; ++col)
                c.Slot(Inset(l.Cells({col,row}),1.5f*u),u,row<config.rows ? 0xded9c9 : 0xd8dfcb);
            for (const auto& stack : player.stacks) {
                const auto* def = config.Find(stack.item.id);
                const auto b = Inset(l.Cells(stack.cell,stack.rotated ? def->height : def->width,
                                                     stack.rotated ? def->width : def->height),1.5f*u);
                const auto hovered = l.Cells(hover.cell);
                const bool focus = hover.region==Region::Grid && b.Contains(hovered.x+l.step/2,hovered.y+l.step/2);
                const bool source = drag && drag->binding<0 && drag->slot==Simulation::EquipmentSlot::None && drag->source==stack.cell;
                c.Slot(b,u,focus && !drag ? 0xffefc5 : 0xece5d3);
                if (focus && !drag) c.Frame(Inset(b,2*u),0xd99843,2*u);
                const bool small = def->Area()==1;
                const float margin = (small ? 18 : 10)*u;
                const float size = std::min({b.w-margin,b.h-margin,90*u});
                c.Icon(stack.item.id,{b.x+(b.w-size)/2-(small ? 3*u : 0),b.y+(b.h-size)/2-(small ? 5*u : 2*u),
                                      size,size},stack.rotated,source);
                const bool split_here = source && drag->split && hover.region!=Region::Grid;
                c.Count(Inset(b,5*u),split_here ? drag->count : stack.item.quantity,u);
            }
            if (drag && view.candidate.primary) {
                const auto outline = [&](const Simulation::InventoryFootprint& footprint, const Simulation::ItemAmount& item) {
                    const auto b = l.Cells(footprint.cell,footprint.width,footprint.height);
                    if (preview==green) {
                        c.Fill(Inset(b,3*u),0xe0efdc);
                        const auto size = std::min({b.w-18*u,b.h-18*u,90*u});
                        c.Icon(item.id,{b.x+(b.w-size)/2,b.y+(b.h-size)/2,size,size},footprint.rotated,true);
                        c.Count(Inset(b,8*u),item.quantity,u);
                    }
                    c.Frame(Inset(b,2*u),preview,3*u);
                };
                outline(*view.candidate.primary,view.candidate.item);
                if (view.candidate.displaced) outline(*view.candidate.displaced,view.candidate.other);
            }
            if (view.feedback!=Simulation::InventoryError::None) {
                const std::string_view reason = Simulation::InventoryMessage(view.feedback);
                const float w = (static_cast<float>(reason.size())*12+28)*u;
                const Box notice{p.x+(p.w-w)/2,std::max(0.f,p.y-34*u),w,30*u};
                c.Cut(notice,4*u,paper);
                c.Text(reason,notice.x+14*u,notice.y+8*u,2*u,red);
            }
        }
        const auto first = l.hotbar.front(), last = l.hotbar.back();
        c.Panel(Inset({first.x,first.y,last.x+last.w-first.x,first.h},-9*u),u);
        for (int i = 0; i < player.unlocked; ++i) {
            const auto b = l.hotbar[i];
            const auto& id = player.bindings[i];
            const bool selected = player.selected==i;
            c.Slot(b,u,selected ? 0xffedb7 : 0xe2ddcc);
            if (selected) {
                c.Frame(Inset(b,u),0xac6526,3*u);
                c.Frame(Inset(b,4*u),gold,2*u);
                c.Cut({b.x+18*u,b.y-9*u,b.w-36*u,7*u},2*u,0xac6526);
                c.Fill({b.x+20*u,b.y-8*u,b.w-40*u,4*u},gold);
            }
            if (!id.empty()) {
                auto icon = Inset(b,12*u);
                icon.y -= 3*u;
                c.Icon(id,icon,false);
                c.Count(Inset(b,6*u),stock.Count(id),u);
            }
            c.Text(std::to_string(i+1),b.x+7*u,b.y+7*u,1.5f*u,selected ? 0x95561e : muted);
            if (drag && drag->binding==i) c.Frame(b,drag->unbind ? red : 0x39759a,3*u);
            else if (hover.region==Region::Hotbar && hover.index==i) c.Frame(b,drag ? preview : green,3*u);
        }
        if (const auto tip = DescribeItem(l,view,config)) {
            const auto b = tip->bounds;
            const float s = tip->scale;
            c.Cut(b,4*s,ink);
            c.Cut(Inset(b,s),3*s,white);
            c.Cut({b.x+s,b.y+s,b.w-2*s,15*s},3*s,forest);
            for (int i=0; i<5; ++i) {
                c.Text(tip->lines[i],b.x+7*s,b.y+(i ? 9+11*i : 5)*s,s,
                       i==0 ? white : (i==4 ? forest : ink));
            }
        }
        return std::move(c.mesh);
    }
}
