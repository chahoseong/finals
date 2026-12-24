workspace "Finals" "Finals 아키텍처" {
    model {
        user = person "User" "게임에 참여하는 플레이어"

        finals = softwareSystem "Finals" "멀티플레이어 3인칭 슈팅 게임" {
            client = container "Game Client" "플레이어의 입력을 처리하고 게임 세계와 상태를 시각적·청각적으로 표현한다."
            server = container "Dedicated Server" "게임 규칙에 따라 플레이어의 행동을 검증하고 게임 상태와 경기 결과를 확정한다."
        }

        user -> client "게임을 플레이한다." "키보드, 마우스"
        client -> server "플레이어의 행동을 요청한다." "Unreal Engine Networking"
        server -> client "게임 상태와 이벤트를 전달한다." "Unreal Engine Networking"

        !element client {
            clientPlayer = component "Player" "플레이어의 입력을 처리하고 캐릭터를 제어한다."
            clientCharacter = component "Character" "캐릭터의 상태와 이동, 조준을 처리한다."
            camera = component "Camera" "3인칭 시점과 카메라 충돌을 처리한다."
            animation = component "Animation" "캐릭터의 이동과 조준 상태를 애니메이션으로 표현한다."
            ui = component "UI" "플레이어에게 게임 정보와 시각적 피드백을 제공한다."

            clientPlayer -> clientCharacter "이동 및 조준 입력을 전달한다." "" "ComponentRelationship"
            clientPlayer -> ui "UI를 생성하고 화면에 표시한다." "" "ComponentRelationship"
            clientCharacter -> camera "조준 상태에 따라 카메라의 거리와 시야각을 조절한다." "" "ComponentRelationship"
            animation -> clientCharacter "이동 및 조준 상태를 참조한다." "" "ComponentRelationship"
            ui -> clientCharacter "조준 전환 상태를 참조한다." "" "ComponentRelationship"
        }

        user -> clientPlayer "캐릭터를 조작한다." "키보드, 마우스" "ComponentRelationship"
        clientCharacter -> server "이동과 조준 입력을 전송한다." "Unreal Engine Networking" "ComponentRelationship"
        server -> clientCharacter "이동과 조준 상태를 동기화한다." "Unreal Engine Networking" "ComponentRelationship"
    }

    views {
        container finals "OverallSystem" {
            title "Finals — Overall System"
            include user client server
            properties {
                "structurizr.metadata" "false"
            }
        }

        component client "GameClient" {
            title "Finals — Game Client"
            include user clientPlayer clientCharacter camera animation ui server
            properties {
                "structurizr.metadata" "false"
            }
        }

        styles {
            element "Element" {
                color #FFFFFF
                fontSize 26
            }
            element "Person" {
                shape Person
                background #173B5D
                width 330
                height 370
            }
            element "Container" {
                background #1168BD
                stroke #0B4884
                width 480
                height 290
            }
            element "Component" {
                shape Component
                description false
                background #FFFFFF
                color #1168BD
                stroke #1168BD
                strokeWidth 5
                width 480
                height 290
            }
            relationship "Relationship" {
                color #33495A
                dashed false
                thickness 3
                width 415
                fontSize 25
            }
            relationship "ComponentRelationship" {
                dashed true
            }
        }
    }

    configuration {
        scope softwaresystem
    }
}
